/*
HALO_MACOS9_PREFIX.H

Force-included ahead of every game unit in the Mac OS 9 build (Retro68's
powerpc-apple-macos-gcc). Like the Linux prefix
(port/linux/include/halo_linux_prefix.h) it gives the game the MSVC and Xbox
SDK environment it assumes, the way gcc needs it; the inline and keyword
handling follows Halo 64's N64 prefix (CC0).

PowerPC is big-endian and, like the Xbox, has 32-bit pointers and longs, so
the game's structures keep their Xbox layouts but every multi-byte value in
memory is big-endian. Map data is little-endian on disc and has to be swapped
before the game reads it (port/macos9/README.md, "Byte order").
*/

#ifndef __HALO_MACOS9_PREFIX_H
#define __HALO_MACOS9_PREFIX_H

#if !defined(__PPC__) && !defined(__powerpc__)
#error the Mac OS 9 build targets PowerPC
#endif

#define HALO_MACOS9 1
#define HALO_BIG_ENDIAN 1

/* ---------- XDK architecture selection (the SDK declarations need one) */

#define _X86_ 1
#define _STDCALL_SUPPORTED 1
#define _INTEGRAL_MAX_BITS 64
/* gcc's <stddef.h> leaves wchar_t out when _WCHAR_T_DEFINED is set (the XDK
headers test it), so it is declared first (-fshort-wchar: 16 bits) */
typedef __WCHAR_TYPE__ wchar_t;
#define _WCHAR_T_DEFINED
#define _USE_MATH_DEFINES
#define __export

/* ---------- calling conventions and MSVC keywords that mean nothing here */

#define __cdecl
#define __stdcall
#define __fastcall
#define _cdecl
#define _stdcall
#define _fastcall
#define __declspec(x)
#define __int8 char
#define __int16 short
#define __int32 int
#define __int64 long long
#define __unaligned
#define __w64
#define __ptr32

/* ---------- MSVC inline semantics

Under gcc's gnu89 rules a plain __inline__ definition is an external one in
every unit; the generated semantics header marks each such name #pragma weak
(tools/linux_msvc_semantics.py --exclude-static). Functions the source
declares static __inline stay private. */

#define __inline __inline__
#define _inline __inline__
#define __forceinline __inline__ __attribute__((always_inline))
#define __NO_INLINE__ 1

#define DECLSPEC_SELECTANY __attribute__((weak))

#define _InterlockedCompareExchange halo_linux_InterlockedCompareExchange
#define _InterlockedDecrement halo_linux_InterlockedDecrement
#define _InterlockedExchange halo_linux_InterlockedExchange
#define _InterlockedExchangeAdd halo_linux_InterlockedExchangeAdd
#define _InterlockedIncrement halo_linux_InterlockedIncrement

/* ---------- structured exception handling: compiled out */

#define __try if (1)
#define __except(filter) else if (0)
#define __finally
#define __leave

/* ---------- session limits: the native builds', so that they can play together */

#include "../../linux/include/halo_port_limits.h"

#ifndef HALO_LINUX_PLATFORM_LAYER
#define FD_SETSIZE HALO_PORT_FD_SETSIZE
#include "../../linux/include/halo_linux_winsock_names.h"
#include "../../linux/include/halo_linux_source_fixups.h"
#endif

#include <stddef.h>

#endif /* __HALO_MACOS9_PREFIX_H */
