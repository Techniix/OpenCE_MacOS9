/*
FILES.C

Files on Mac OS 9's File Manager: what the C library asks of the system
(newlib's _open_r and the rest, in place of Retro68's, which knows no
folders, times or errors), and the file half of port/linux/src/posix.h.

The platform layer's paths have slashes: "./maps/ui.map" is :maps:ui.map,
from the program's own folder, and "/Macintosh HD/Halo" is Macintosh HD:Halo.
Names compare without case, as the volume does. A path the File Manager takes
is 255 characters at most, and a name 31.
*/

#include <errno.h>
#include <fcntl.h>
#include <reent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <Multiverse.h>

#include "posix.h"

/* what the toolchain's own headers leave out (InterfaceLib has them) */
typedef struct
{
	long latitude, longitude;
	/* a flag for summer time in the high byte, the seconds east in the rest */
	long zone;
} MacLocation;
extern pascal void ReadLocation(MacLocation *location);
extern pascal OSErr HSetFLock(short volume, long folder, ConstStr255Param name);
extern pascal OSErr HRstFLock(short volume, long folder, ConstStr255Param name);
extern pascal OSErr DirCreate(short volume, long parent, ConstStr255Param name, long *created);

/* (descriptors 0 to 2 are the console's: log.c) */
#define FIRST_DESCRIPTOR 10
/* seconds from 1904, the Mac's, to 1970 */
#define MAC_EPOCH 2082844800UL

int macos9_log_write(const void *data, unsigned long size);

/* ---------- names and errors */

static int error_to_errno(OSErr error)
{
	switch (error)
	{
	case noErr: return 0;
	case fnfErr:
	case dirNFErr:
	case nsvErr: return ENOENT;
	case dupFNErr: return EEXIST;
	case dskFulErr:
	case dirFulErr: return ENOSPC;
	case tmfoErr: return EMFILE;
	case bdNamErr: return EINVAL;
	case wPrErr:
	case vLckdErr: return EROFS;
	case fLckdErr:
	case permErr:
	case opWrErr:
	case wrPermErr:
	case fBsyErr: return EACCES;
	case rfNumErr:
	case fnOpnErr: return EBADF;
	case memFullErr: return ENOMEM;
	default: return EIO;
	}
}

static int fail(OSErr error)
{
	errno = error_to_errno(error);
	return -1;
}

/* a path with slashes as the File Manager's; 0 if it is too long */
static int mac_path(const char *path, Str255 result)
{
	int length = 0;
	int absolute = *path == '/';

	if (!absolute)
		result[++length] = ':';
	while (*path)
	{
		size_t size;

		while (*path == '/')
			path++;
		size = strcspn(path, "/");
		if (size == 0)
			break;
		if (size == 1 && path[0] == '.')
		{
			path++;
			continue;
		}
		if (size == 2 && path[0] == '.' && path[1] == '.')
		{
			/* (a colon more is the folder above) */
			if (length >= 253)
				return 0;
			if (length && result[length] != ':')
				result[++length] = ':';
			result[++length] = ':';
			path += 2;
			continue;
		}
		if (length && result[length] != ':')
			result[++length] = ':';
		if (length + (int)size > 254)
			return 0;
		memcpy(result + length + 1, path, size);
		length += (int)size;
		path += size;
	}
	/* (a volume alone is a name with its colon) */
	if (absolute && !memchr(result + 1, ':', length))
		result[++length] = ':';
	result[0] = (unsigned char)length;
	return 1;
}

/* the catalogue's entry of a path */
static OSErr catalogue(const char *path, CInfoPBRec *block, Str255 name)
{
	memset(block, 0, sizeof(*block));
	if (!mac_path(path, name))
		return bdNamErr;
	block->hFileInfo.ioNamePtr = name;
	return PBGetCatInfoSync(block);
}

static int is_folder(const CInfoPBRec *block)
{
	return (block->hFileInfo.ioFlAttrib & 0x10) != 0;
}

static unsigned long local_offset(void)
{
	static int known;
	static long offset;

	if (!known)
	{
		MacLocation location;

		memset(&location, 0, sizeof(location));
		ReadLocation(&location);
		/* (three bytes, signed) */
		offset = location.zone & 0x00FFFFFF;
		if (offset & 0x00800000)
			offset |= (long)0xFF000000;
		known = 1;
	}
	return (unsigned long)offset;
}

/* the Mac's local time as Unix's, and back */
static unsigned long unix_time(unsigned long mac_time)
{
	return mac_time - MAC_EPOCH - local_offset();
}

/* ---------- the C library's files */

void *_sbrk_r(struct _reent *reent, ptrdiff_t increment)
{
	(void)reent;
	return NewPtrClear(increment);
}

/* A file made longer all at once (the game's caches of maps: 750 MB, of which
a level fills some) is only remembered to be: the File Manager would give it
all that room on the disk, where Unix's files have holes. It grows as it is
written, and what is not there yet reads as zeros. The same goes for a place
past its end. */
enum
{
	OPEN_FILE_COUNT = 64,
	/* (what is less than this is made) */
	PROMISE_LEAST = 0x100000,
};

static struct open_file
{
	short file;
	/* the size it is said to have, if more than it has */
	long promised;
	/* the place in it, if past its end; or -1 */
	long beyond;
} open_files[OPEN_FILE_COUNT];

static struct open_file *open_file(short file)
{
	static struct open_file none;
	int index;

	for (index = 0; index < OPEN_FILE_COUNT; index++)
		if (open_files[index].file == file)
			return &open_files[index];
	none.promised = 0;
	none.beyond = -1;
	return &none;
}

static OSErr file_size(short file, long *size)
{
	OSErr error = GetEOF(file, size);

	if (error == noErr && open_file(file)->promised > *size)
		*size = open_file(file)->promised;
	return error;
}

static OSErr file_place(short file, long *position)
{
	struct open_file *open = open_file(file);

	if (open->beyond < 0)
		return GetFPos(file, position);
	*position = open->beyond;
	return noErr;
}

static OSErr set_position(short file, long position)
{
	struct open_file *open = open_file(file);
	OSErr error = SetFPos(file, fsFromStart, position);

	open->beyond = -1;
	if (error == eofErr)
	{
		open->beyond = position;
		error = noErr;
	}
	return error;
}

static OSErr set_size(short file, long size)
{
	struct open_file *open = open_file(file);
	long now;
	OSErr error = GetEOF(file, &now);

	if (error != noErr)
		return error;
	open->promised = 0;
	if (open->file == file && size - now >= PROMISE_LEAST)
	{
		open->promised = size;
		return noErr;
	}
	return SetEOF(file, size);
}

int _open_r(struct _reent *reent, const char *path, int flags, int mode)
{
	Str255 name;
	short file;
	SInt8 permission = (flags & O_ACCMODE) == O_RDONLY ? fsRdPerm : fsRdWrPerm;
	OSErr error;

	(void)mode;
	if (!mac_path(path, name))
	{
		reent->_errno = ENAMETOOLONG;
		return -1;
	}
	if (flags & O_CREAT)
	{
		/* (what a player may read opens in SimpleText) */
		const char *end = strrchr(path, '.');
		int text = end && (!strcmp(end, ".txt") || !strcmp(end, ".toml"));

		error = HCreate(0, 0, name, text ? 'ttxt' : 'HalO', text ? 'TEXT' : 'data');
		if (error != noErr && (error != dupFNErr || (flags & O_EXCL)))
		{
			reent->_errno = error_to_errno(error);
			return -1;
		}
	}
	error = HOpenDF(0, 0, name, permission, &file);
	if (error == noErr && (flags & O_TRUNC))
	{
		error = SetEOF(file, 0);
		if (error != noErr)
			FSClose(file);
	}
	if (error == noErr && (flags & O_APPEND))
		SetFPos(file, fsFromLEOF, 0);
	if (error != noErr)
	{
		reent->_errno = error_to_errno(error);
		return -1;
	}
	{
		/* (file numbers are never 0) */
		struct open_file *open = open_file(0);

		if (open->file == 0 && open >= open_files && open < open_files + OPEN_FILE_COUNT)
		{
			open->file = file;
			open->promised = 0;
			open->beyond = -1;
		}
	}
	return file + FIRST_DESCRIPTOR;
}

int _close_r(struct _reent *reent, int descriptor)
{
	OSErr error;

	if (descriptor < FIRST_DESCRIPTOR)
		return 0;
	open_file((short)(descriptor - FIRST_DESCRIPTOR))->file = 0;
	error = FSClose((short)(descriptor - FIRST_DESCRIPTOR));
	if (error == noErr)
		return 0;
	reent->_errno = error_to_errno(error);
	return -1;
}

ssize_t _read_r(struct _reent *reent, int descriptor, void *buffer, size_t size)
{
	short file = (short)(descriptor - FIRST_DESCRIPTOR);
	struct open_file *open;
	long count = (long)size, position;
	OSErr error = noErr;

	if (descriptor < FIRST_DESCRIPTOR)
		return 0;
	open = open_file(file);
	if (open->beyond >= 0)
		count = 0;
	else
		error = FSRead(file, &count, buffer);
	if (error == eofErr || open->beyond >= 0)
	{
		if (count < (long)size && open->promised && file_place(file, &position) == noErr && position < open->promised)
		{
			long rest = open->promised - position < (long)size - count ? open->promised - position : (long)size - count;

			memset((char *)buffer + count, 0, (size_t)rest);
			count += rest;
			open->beyond = position + rest;
		}
		error = noErr;
	}
	if (error == noErr)
		return count;
	reent->_errno = error_to_errno(error);
	return -1;
}

ssize_t _write_r(struct _reent *reent, int descriptor, const void *buffer, size_t size)
{
	short file = (short)(descriptor - FIRST_DESCRIPTOR);
	struct open_file *open;
	long count = (long)size;
	OSErr error = noErr;

	if (descriptor < FIRST_DESCRIPTOR)
		return macos9_log_write(buffer, size);
	open = open_file(file);
	if (open->beyond >= 0)
	{
		error = SetEOF(file, open->beyond);
		if (error == noErr)
			error = SetFPos(file, fsFromStart, open->beyond);
		open->beyond = -1;
	}
	if (error == noErr)
		error = FSWrite(file, &count, buffer);
	if (error == noErr)
		return count;
	reent->_errno = error_to_errno(error);
	return -1;
}

off_t _lseek_r(struct _reent *reent, int descriptor, off_t offset, int whence)
{
	short file = (short)(descriptor - FIRST_DESCRIPTOR);
	long position = 0;
	OSErr error = noErr;

	if (descriptor < FIRST_DESCRIPTOR)
	{
		reent->_errno = ESPIPE;
		return -1;
	}
	if (whence == SEEK_CUR)
		error = file_place(file, &position);
	else if (whence == SEEK_END)
		error = file_size(file, &position);
	position += offset;
	if (error == noErr && position < 0)
	{
		reent->_errno = EINVAL;
		return -1;
	}
	if (error == noErr && (whence != SEEK_CUR || offset))
		error = set_position(file, position);
	if (error == noErr)
		return position;
	reent->_errno = error_to_errno(error);
	return -1;
}

int _isatty_r(struct _reent *reent, int descriptor)
{
	(void)reent;
	return descriptor < FIRST_DESCRIPTOR;
}

int _fstat_r(struct _reent *reent, int descriptor, struct stat *information)
{
	long size;

	memset(information, 0, sizeof(*information));
	if (descriptor < FIRST_DESCRIPTOR)
	{
		information->st_mode = S_IFCHR;
		return 0;
	}
	if (file_size((short)(descriptor - FIRST_DESCRIPTOR), &size) != noErr)
	{
		reent->_errno = EBADF;
		return -1;
	}
	information->st_mode = S_IFREG | 0644;
	information->st_size = size;
	information->st_blksize = 0x4000;
	return 0;
}

int _stat_r(struct _reent *reent, const char *path, struct stat *information)
{
	struct posix_file_information file;

	if (posix_stat(path, &file) != 0)
	{
		reent->_errno = errno;
		return -1;
	}
	memset(information, 0, sizeof(*information));
	information->st_mode = file.flags & _posix_file_is_directory ? S_IFDIR | 0755 : S_IFREG | 0644;
	information->st_size = file.size_low;
	information->st_blksize = 0x4000;
	information->st_mtime = file.modification_seconds;
	return 0;
}

int _unlink_r(struct _reent *reent, const char *path)
{
	Str255 name;
	OSErr error = mac_path(path, name) ? HDelete(0, 0, name) : bdNamErr;

	if (error == noErr)
		return 0;
	reent->_errno = error_to_errno(error);
	return -1;
}

int rmdir(const char *path)
{
	return _unlink_r(_REENT, path);
}

int _mkdir_r(struct _reent *reent, const char *path, int mode)
{
	(void)mode;
	if (posix_make_directory(path) == 0)
		return 0;
	reent->_errno = errno;
	return -1;
}

/* the last name of a path, and the length of what is before it */
static const char *last_name(const char *path, size_t *folder_length)
{
	const char *slash = strrchr(path, '/');

	*folder_length = slash ? (size_t)(slash - path) + 1 : 0;
	return slash ? slash + 1 : path;
}

/* a new name in the same folder, or another folder of the volume, or both;
over a file that has the name already, as Unix's rename */
int _rename_r(struct _reent *reent, const char *from, const char *to)
{
	size_t from_folder, to_folder;
	const char *from_name = last_name(from, &from_folder), *to_name = last_name(to, &to_folder);
	Str255 name, wanted;
	OSErr error;

	if (!mac_path(from, name) || strlen(to_name) > 31)
	{
		reent->_errno = ENAMETOOLONG;
		return -1;
	}
	if (strcmp(from, to) == 0)
		return 0;
	_unlink_r(reent, to);
	if (from_folder != to_folder || strncmp(from, to, from_folder) != 0)
	{
		CInfoPBRec folder;
		CMovePBRec move;
		Str255 folder_path;
		char text[256];

		if (to_folder >= sizeof(text) || to_folder + strlen(from_name) >= sizeof(text))
		{
			reent->_errno = ENAMETOOLONG;
			return -1;
		}
		memcpy(text, to, to_folder);
		text[to_folder] = '\0';
		error = catalogue(to_folder ? text : ".", &folder, folder_path);
		if (error == noErr)
		{
			memset(&move, 0, sizeof(move));
			move.ioNamePtr = name;
			move.ioNewDirID = folder.dirInfo.ioDrDirID;
			error = PBCatMoveSync(&move);
		}
		if (error != noErr)
		{
			reent->_errno = error_to_errno(error);
			return -1;
		}
		strcpy(text + to_folder, from_name);
		mac_path(text, name);
	}
	if (strcmp(from_name, to_name) != 0)
	{
		wanted[0] = (unsigned char)strlen(to_name);
		memcpy(wanted + 1, to_name, wanted[0]);
		error = HRename(0, 0, name, wanted);
		if (error != noErr)
		{
			reent->_errno = error_to_errno(error);
			return -1;
		}
	}
	return 0;
}

int _link_r(struct _reent *reent, const char *from, const char *to)
{
	(void)from;
	(void)to;
	reent->_errno = EPERM;
	return -1;
}

/* ---------- posix.h's */

int posix_stat(const char *path, struct posix_file_information *information)
{
	CInfoPBRec block;
	Str255 name;
	OSErr error = catalogue(path, &block, name);

	if (error != noErr)
		return fail(error);
	memset(information, 0, sizeof(*information));
	if (is_folder(&block))
	{
		information->flags = _posix_file_is_directory;
		information->modification_seconds = unix_time(block.dirInfo.ioDrMdDat);
		information->creation_seconds = unix_time(block.dirInfo.ioDrCrDat);
	}
	else
	{
		if (block.hFileInfo.ioFlAttrib & 1)
			information->flags = _posix_file_is_read_only;
		information->size_low = (posix_ulong)block.hFileInfo.ioFlLgLen;
		information->modification_seconds = unix_time(block.hFileInfo.ioFlMdDat);
		information->creation_seconds = unix_time(block.hFileInfo.ioFlCrDat);
	}
	information->access_seconds = information->modification_seconds;
	return 0;
}

int posix_fstat(int descriptor, struct posix_file_information *information)
{
	long size;
	OSErr error = file_size((short)(descriptor - FIRST_DESCRIPTOR), &size);

	if (error != noErr)
		return fail(error);
	memset(information, 0, sizeof(*information));
	information->size_low = (posix_ulong)size;
	return 0;
}

int posix_set_file_times(const char *path, posix_ulong access_seconds, posix_ulong access_nanoseconds,
	posix_ulong modification_seconds, posix_ulong modification_nanoseconds)
{
	CInfoPBRec block;
	Str255 name;
	OSErr error;

	(void)access_seconds;
	(void)access_nanoseconds;
	(void)modification_nanoseconds;
	if (!modification_seconds)
		return 0;
	error = catalogue(path, &block, name);
	if (error == noErr)
	{
		unsigned long time = modification_seconds + MAC_EPOCH + local_offset();

		/* (the call left the folder's number where the next takes the parent's) */
		if (is_folder(&block))
			block.dirInfo.ioDrMdDat = time;
		else
			block.hFileInfo.ioFlMdDat = time;
		block.hFileInfo.ioDirID = 0;
		mac_path(path, name);
		error = PBSetCatInfoSync(&block);
	}
	return error == noErr ? 0 : fail(error);
}

int posix_seek(int descriptor, posix_long offset_low, posix_long offset_high, int whence,
	posix_ulong *position_low, posix_ulong *position_high)
{
	long position;

	(void)offset_high;
	position = lseek(descriptor, offset_low, whence);
	if (position < 0)
		return -1;
	if (position_low)
		*position_low = (posix_ulong)position;
	if (position_high)
		*position_high = 0;
	return 0;
}

int posix_truncate(int descriptor, posix_ulong size_low, posix_ulong size_high)
{
	OSErr error = size_high ? dskFulErr : set_size((short)(descriptor - FIRST_DESCRIPTOR), (long)size_low);

	return error == noErr ? 0 : fail(error);
}

int posix_disk_space(const char *path, posix_ulong *free_low, posix_ulong *free_high,
	posix_ulong *total_low, posix_ulong *total_high)
{
	HParamBlockRec block;
	unsigned long long free_bytes, total_bytes;
	OSErr error;

	(void)path;
	memset(&block, 0, sizeof(block));
	error = PBHGetVInfoSync(&block);
	if (error != noErr)
		return fail(error);
	free_bytes = (unsigned long long)(unsigned short)block.volumeParam.ioVFrBlk *
		(unsigned long)block.volumeParam.ioVAlBlkSiz;
	total_bytes = (unsigned long long)(unsigned short)block.volumeParam.ioVNmAlBlks *
		(unsigned long)block.volumeParam.ioVAlBlkSiz;
	if (free_low)
		*free_low = (posix_ulong)free_bytes;
	if (free_high)
		*free_high = (posix_ulong)(free_bytes >> 32);
	if (total_low)
		*total_low = (posix_ulong)total_bytes;
	if (total_high)
		*total_high = (posix_ulong)(total_bytes >> 32);
	return 0;
}

int posix_set_read_only(const char *path, int read_only)
{
	Str255 name;
	OSErr error = bdNamErr;

	if (mac_path(path, name))
		error = read_only ? HSetFLock(0, 0, name) : HRstFLock(0, 0, name);
	return error == noErr ? 0 : fail(error);
}

int posix_make_directory(const char *path)
{
	Str255 name;
	long identifier;
	OSErr error = mac_path(path, name) ? DirCreate(0, 0, name, &identifier) : bdNamErr;

	return error == noErr ? 0 : fail(error);
}

struct directory
{
	short volume;
	long identifier;
	short index;
};

void *posix_directory_open(const char *path)
{
	struct directory *directory;
	CInfoPBRec block;
	Str255 name;
	OSErr error = catalogue(path, &block, name);

	if (error == noErr && !is_folder(&block))
	{
		errno = ENOTDIR;
		return NULL;
	}
	directory = error == noErr ? malloc(sizeof(*directory)) : NULL;
	if (!directory)
	{
		fail(error == noErr ? memFullErr : error);
		return NULL;
	}
	directory->volume = block.dirInfo.ioVRefNum;
	directory->identifier = block.dirInfo.ioDrDirID;
	directory->index = 0;
	/* (a path with a volume's name in it is on that volume, whose number the
	call does not give back) */
	if (*path == '/')
	{
		FSSpec file;

		mac_path(path, name);
		if (FSMakeFSSpec(0, 0, name, &file) == noErr)
			directory->volume = file.vRefNum;
	}
	return directory;
}

int posix_directory_next(void *handle, char *name, posix_ulong name_size)
{
	struct directory *directory = handle;
	CInfoPBRec block;
	Str255 found;

	memset(&block, 0, sizeof(block));
	found[0] = 0;
	block.hFileInfo.ioNamePtr = found;
	block.hFileInfo.ioVRefNum = directory->volume;
	block.hFileInfo.ioDirID = directory->identifier;
	block.hFileInfo.ioFDirIndex = ++directory->index;
	if (PBGetCatInfoSync(&block) != noErr || found[0] >= name_size)
		return 0;
	memcpy(name, found + 1, found[0]);
	name[found[0]] = '\0';
	return 1;
}

void posix_directory_close(void *directory)
{
	free(directory);
}

/* (the volume finds a name in any case: only its own spelling is wanted) */
int posix_find_entry_case_insensitive(const char *directory, const char *name, char *result, posix_ulong result_size)
{
	void *handle = posix_directory_open(directory);
	int found = 0;

	if (!handle)
		return 0;
	while (!found && posix_directory_next(handle, result, result_size))
		found = strcasecmp(result, name) == 0;
	posix_directory_close(handle);
	return found;
}
