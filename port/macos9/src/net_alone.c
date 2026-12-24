/*
NET_ALONE.C

The network of a machine alone: port/web/src/web_net.c's sockets, which a
local game plays through, with none of the browser's ways out of it. Open
Transport's sockets are to take its place.
*/

#include <stdlib.h>

/* a frame to another machine: there is none (what it is given is its own to
free) */
void web_js_net_send(unsigned int address, int reliable, unsigned char *frame, int size)
{
	(void)address;
	(void)reliable;
	(void)size;
	free(frame);
}

void web_js_websocket_open(int index, unsigned int connection, const char *url)
{
	(void)index;
	(void)connection;
	(void)url;
}

void web_js_websocket_send(int index, unsigned int connection, unsigned char *bytes, int size)
{
	(void)index;
	(void)connection;
	(void)size;
	free(bytes);
}

void web_js_websocket_close(int index, unsigned int connection)
{
	(void)index;
	(void)connection;
}
