/*
ABSENT.C

What the platform layer links against and Mac OS 9 does without: the
self-updater and its HTTPS, internet play's DTLS and its router (UPnP), a
dedicated server's web port and signals. Each answers as the platform layer
expects of a system that has none.
*/

#include "platform.h"
#include "posix.h"
#include "posix_server.h"
#include "server_console.h"
#include "server_http.h"
#include "update.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int none(char *error, int error_size)
{
	if (error && error_size > 0)
		snprintf(error, (size_t)error_size, "not on Mac OS 9");
	return 0;
}

/* ---------- the self-updater (updater.c, posix_update.c) */

struct SDL_Window;

void updater_start(void)
{
}

void updater_poll(struct SDL_Window *window)
{
	(void)window;
}

int updater_server_check(void)
{
	return 0;
}

long updater_server_available(void)
{
	return 0;
}

long updater_server_available_network_version(void)
{
	return 0;
}

int updater_server_install_start(void)
{
	return 0;
}

int updater_server_install_poll(char *error, int size)
{
	return none(error, size);
}

int update_https_request(const char *method, const char *url, const char *headers, const void *body,
	unsigned long body_size, unsigned long maximum, struct update_response *response, char *error, int error_size)
{
	(void)method;
	(void)url;
	(void)headers;
	(void)body;
	(void)body_size;
	(void)maximum;
	memset(response, 0, sizeof(*response));
	return none(error, error_size);
}

/* ---------- internet play's router and DTLS (posix_upnp.c, posix_dtls.c) */

int posix_upnp_forward_udp(unsigned short port, unsigned short preferred_port, posix_ulong *external_address,
	unsigned short *external_port, char *error, int error_size)
{
	(void)port;
	(void)preferred_port;
	(void)external_address;
	(void)external_port;
	return none(error, error_size);
}

void posix_upnp_stop_forwarding_udp(unsigned short external_port)
{
	(void)external_port;
}

int posix_dtls_fingerprint(unsigned char *fingerprint)
{
	(void)fingerprint;
	return 0;
}

int posix_dtls_open(void)
{
	return -1;
}

void posix_dtls_close(int handle)
{
	(void)handle;
}

void posix_dtls_input(int handle, const void *data, int size)
{
	(void)handle;
	(void)data;
	(void)size;
}

int posix_dtls_receive(int handle, posix_ulong now, void *buffer, int size)
{
	(void)handle;
	(void)now;
	(void)buffer;
	(void)size;
	return -1;
}

int posix_dtls_send(int handle, const void *data, int size)
{
	(void)handle;
	(void)data;
	(void)size;
	return 0;
}

int posix_dtls_output(int handle, void *buffer, int size)
{
	(void)handle;
	(void)buffer;
	(void)size;
	return 0;
}

int posix_dtls_peer_fingerprint(int handle, unsigned char *fingerprint)
{
	(void)handle;
	(void)fingerprint;
	return 0;
}

void posix_hmac_sha1(const void *key, int key_size, const void *data, int size, unsigned char *digest)
{
	(void)key;
	(void)key_size;
	(void)data;
	(void)size;
	memset(digest, 0, 20);
}

/* ---------- a dedicated server's (posix_server.c, server_http.c) */

void posix_server_signals_install(void)
{
}

int posix_server_signals_take(int *quit_signal)
{
	*quit_signal = 0;
	return 0;
}

void posix_server_quit_deadline(int seconds, int exit_code)
{
	(void)seconds;
	(void)exit_code;
}

void posix_server_stdout_line_buffered(void)
{
}

int posix_server_stdin_is_terminal(void)
{
	return 0;
}

int posix_server_stdin_read(char *buffer, int size)
{
	(void)buffer;
	(void)size;
	return -1;
}

unsigned long posix_server_resident_bytes(void)
{
	return 0;
}

unsigned long posix_server_cpu_milliseconds(void)
{
	return GetTickCount();
}

int posix_server_rename(const char *from, const char *to)
{
	return rename(from, to) == 0;
}

int posix_server_write_file(const char *path, const char *text, unsigned long size)
{
	FILE *file = fopen(path, "wb");
	int written;

	if (!file)
		return 0;
	written = fwrite(text, 1, size, file) == size;
	return fclose(file) == 0 && written;
}

int posix_server_private_file(const char *path)
{
	(void)path;
	return 1;
}

int posix_server_write_private_file(const char *path, const void *data, unsigned long size)
{
	return posix_server_write_file(path, data, size);
}

int posix_server_remove(const char *path)
{
	return remove(path) == 0;
}

unsigned long posix_server_unix_seconds(void)
{
	return (unsigned long)time(NULL);
}

long long posix_server_unix_milliseconds(void)
{
	struct timespec now;

	clock_gettime(CLOCK_REALTIME, &now);
	return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

void posix_server_utc_text(unsigned long seconds, char *text, int size)
{
	time_t value = (time_t)seconds;

	strftime(text, (size_t)size, "%Y-%m-%dT%H:%M:%SZ", gmtime(&value));
}

void posix_server_local_text(unsigned long seconds, char *text, int size)
{
	time_t value = (time_t)seconds;

	strftime(text, (size_t)size, "%Y-%m-%d %H:%M:%S", localtime(&value));
}

int server_http_start(void)
{
	return 1;
}

void server_http_main_thread(void)
{
}

void server_http_capabilities(struct server_json *json, const char *key)
{
	(void)json;
	(void)key;
}
