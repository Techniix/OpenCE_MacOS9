/*
NET_OT.C

The other machines of the network, through Open Transport.

The game's sockets are port/web/src/web_net.c's: a machine's own, whose
streams and datagrams go from one to the other inside it (a game on one
machine has its host and its players talk so), and which hands over what is
for another machine, and takes what comes from one, as frames (there the
browsers' WebRTC carries them). Here they go out as what they are, UDP and
TCP, so that any other build of the game, a PC's as well, finds a Mac's games
and is found:

- a datagram socket's port has a UDP endpoint of its own from when the socket
  is bound, which sends its datagrams and takes those that come to it;
- a listening socket's port has a TCP endpoint that listens, and each
  connection it is offered one more;
- a stream opened to another machine has a TCP endpoint; what is sent before
  the other end answered, or faster than it takes it, waits here.

Nothing here waits for the network, and Open Transport is not asked to call
back: its endpoints do not block, and are looked at whenever the game looks
at its sockets (web_net_machine_poll). A Mac with no Open Transport, or no
TCP/IP set up, plays alone.

Open Transport's libraries are found when the game starts rather than linked
with, so that the game starts without them. The names ending in Priv are what
the system exports for the functions Apple's headers name without it: the
glue applications link with adds the application's own record.
*/

#include <stdlib.h>
#include <string.h>

#include "net_ot.h"

/* ---------- internet play's brokers: not here */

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

#ifndef macintosh

/* (port/macos9/tools/bench_game.py: a machine alone) */
unsigned int web_net_machine_address(void)
{
	return 0;
}

unsigned int web_net_machine_broadcast(void)
{
	return 0xFFFFFFFFu;
}

void web_net_machine_port(int stream, unsigned short port, int open)
{
	(void)stream;
	(void)port;
	(void)open;
}

void web_net_machine_poll(void)
{
}

void web_js_net_send(unsigned int address, int reliable, unsigned char *frame, int size)
{
	(void)address;
	(void)reliable;
	(void)size;
	free(frame);
}

#else

#include <Multiverse.h>

void platform_log(char const *format, ...);

/* ---------- Open Transport (OpenTransport.h, OpenTptInternet.h: the
toolchain's headers leave them out) */

typedef void *EndpointRef;
typedef long OTResult;

struct ot_buffer
{
	unsigned long maximum;
	unsigned long length;
	void *data;
};

struct ot_bind
{
	struct ot_buffer address;
	unsigned long queue_length;
};

struct ot_call
{
	struct ot_buffer address, options, data;
	long sequence;
};

struct ot_datagram
{
	struct ot_buffer address, options, data;
};

struct ot_option
{
	unsigned long length, level, name, status, value;
};

struct ot_options
{
	struct ot_buffer options;
	unsigned long flags;
};

struct ot_address
{
	unsigned short family;
	unsigned short port;
	unsigned long host;
	unsigned char unused[8];
};

/* (InetInterfaceInfo: its beginning, and room for the rest) */
struct ot_interface
{
	unsigned long address, mask, broadcast, gateway, name_server;
	unsigned char rest[1024];
};

/* the application's record: Apple's glue points it at two variables of its
own, empty, and clears the rest */
struct ot_client
{
	unsigned long reserved0[2];
	void *first, *second;
	unsigned long reserved1[12];
};

enum
{
	OT_FAMILY_INET = 2,

	OT_NO_DATA = -3162,
	OT_FLOW = -3161,
	OT_LOOK = -3158,

	OT_EVENT_LISTEN = 0x0001,
	OT_EVENT_CONNECT = 0x0002,
	OT_EVENT_DISCONNECT = 0x0010,
	OT_EVENT_DATAGRAM_ERROR = 0x0040,
	OT_EVENT_ORDERLY_RELEASE = 0x0080,

	OT_NEGOTIATE = 0x0004,
	OT_LEVEL_IP = 0,
	OT_LEVEL_TCP = 6,
	OT_IP_REUSE_ADDRESS = 0x0004,
	OT_IP_BROADCAST = 0x0020,
	OT_TCP_NODELAY = 0x0001,

	/* InitOpenTransport's */
	OT_INITIALIZE = 3,
	OT_DEFAULT_INTERFACE = -1,

	/* Gestalt's 'otan': Open Transport is there; TCP/IP is */
	OT_PRESENT = 1 << 0,
	OT_TCP_PRESENT = 1 << 4,
};

#define OT_FUNCTIONS(X) \
	X(client_util, long, InitOpenTransportPriv, (unsigned long flags, struct ot_client *client)) \
	X(client_util, void, CloseOpenTransportPriv, (struct ot_client *client)) \
	X(client_util, void *, OTCreateConfiguration, (const char *path)) \
	X(client, EndpointRef, OTOpenEndpointPriv, (void *configuration, unsigned long flags, void *information, \
		long *error, struct ot_client *client)) \
	X(client, OTResult, OTCloseProviderPriv, (EndpointRef endpoint, struct ot_client *client)) \
	X(client, OTResult, OTBind, (EndpointRef endpoint, struct ot_bind *request, struct ot_bind *result)) \
	X(client, OTResult, OTUnbind, (EndpointRef endpoint)) \
	X(client, OTResult, OTSetNonBlocking, (EndpointRef endpoint)) \
	X(client, OTResult, OTSetSynchronous, (EndpointRef endpoint)) \
	X(client, OTResult, OTLook, (EndpointRef endpoint)) \
	X(client, OTResult, OTOptionManagement, (EndpointRef endpoint, struct ot_options *request, \
		struct ot_options *result)) \
	X(client, OTResult, OTSndUData, (EndpointRef endpoint, struct ot_datagram *datagram)) \
	X(client, OTResult, OTRcvUData, (EndpointRef endpoint, struct ot_datagram *datagram, unsigned long *flags)) \
	X(client, OTResult, OTRcvUDErr, (EndpointRef endpoint, void *error)) \
	X(client, OTResult, OTListen, (EndpointRef endpoint, struct ot_call *call)) \
	X(client, OTResult, OTAccept, (EndpointRef endpoint, EndpointRef accepted, struct ot_call *call)) \
	X(client, OTResult, OTConnect, (EndpointRef endpoint, struct ot_call *request, struct ot_call *result)) \
	X(client, OTResult, OTRcvConnect, (EndpointRef endpoint, struct ot_call *result)) \
	X(client, OTResult, OTSnd, (EndpointRef endpoint, const void *data, unsigned long size, unsigned long flags)) \
	X(client, OTResult, OTRcv, (EndpointRef endpoint, void *data, unsigned long size, unsigned long *flags)) \
	X(client, OTResult, OTSndDisconnect, (EndpointRef endpoint, struct ot_call *call)) \
	X(client, OTResult, OTRcvDisconnect, (EndpointRef endpoint, void *discon)) \
	X(client, OTResult, OTSndOrderlyDisconnect, (EndpointRef endpoint)) \
	X(client, OTResult, OTRcvOrderlyDisconnect, (EndpointRef endpoint)) \
	X(internet, long, OTInetGetInterfaceInfo, (struct ot_interface *information, long which))

#define X(library, type, name, parameters) static type (*p_##name) parameters;
OT_FUNCTIONS(X)
#undef X

/* ---------- what is open */

enum
{
	MAXIMUM_PORTS = 16,
	MAXIMUM_STREAMS = 48,
	MAXIMUM_DATAGRAM = 8192,
	/* a stream whose other end takes nothing is given up at this much */
	MAXIMUM_WAITING = 512 * 1024,
	/* the most looked at each time, so that a flood does not hold the game */
	DATAGRAMS_A_POLL = 128,
	LISTEN_QUEUE = 8,
	/* ticks: a stream closed here is let go of when its other end has closed
	too, or after this */
	CLOSING_TICKS = 5 * 60,
	/* ticks: how often the machine's address is asked for */
	ADDRESS_TICKS = 2 * 60,
};

/* a socket's port: the UDP endpoint of a datagram socket's, or the TCP
endpoint that listens for a stream's */
struct ot_port
{
	EndpointRef endpoint;
	unsigned short port;
	int stream;
};

struct ot_waiting
{
	struct ot_waiting *next;
	unsigned char *frame;
	unsigned long at, size;
};

enum
{
	_stream_free = 0,
	_stream_connecting,
	_stream_open,
	/* closed by the game: what waits is sent, then the end */
	_stream_closing,
	/* (its end sent) */
	_stream_closed,
};

struct ot_stream
{
	int state;
	EndpointRef endpoint;
	/* what web_net.c knows it by */
	unsigned int address;
	unsigned long connection;
	int opened_here;
	/* the other end sent its end */
	int ended;
	struct ot_waiting *first, *last;
	unsigned long waiting;
	unsigned long closed_ticks;
};

static struct
{
	int tried, ready;
	struct ot_client client;
	unsigned long first[4], second[4];
	unsigned int address, broadcast;
	unsigned long asked_ticks;
	struct ot_port ports[MAXIMUM_PORTS];
	struct ot_stream streams[MAXIMUM_STREAMS];
	unsigned long next_connection;
	int polling;
	unsigned char data[NET_FRAME_DATAGRAM_HEADER + MAXIMUM_DATAGRAM];
} ot;

/* ---------- endpoints */

static void ot_set_option(EndpointRef endpoint, unsigned long level, unsigned long name)
{
	struct ot_option option;
	struct ot_options request;

	option.length = sizeof(option);
	option.level = level;
	option.name = name;
	option.status = 0;
	option.value = 1;
	request.options.maximum = sizeof(option);
	request.options.length = sizeof(option);
	request.options.data = &option;
	request.flags = OT_NEGOTIATE;
	p_OTOptionManagement(endpoint, &request, &request);
}

static void ot_close(EndpointRef endpoint)
{
	if (endpoint)
		p_OTCloseProviderPriv(endpoint, &ot.client);
}

static EndpointRef ot_open(const char *path)
{
	long error = 0;
	EndpointRef endpoint = p_OTOpenEndpointPriv(p_OTCreateConfiguration(path), 0, NULL, &error, &ot.client);

	if (error || !endpoint)
	{
		platform_log("network: Open Transport opens no %s endpoint (error %ld)", path, error);
		return NULL;
	}
	p_OTSetSynchronous(endpoint);
	p_OTSetNonBlocking(endpoint);
	return endpoint;
}

/* to the port at every address the machine has (0: any port) */
static int ot_bind_port(EndpointRef endpoint, unsigned short port, unsigned long queue_length)
{
	struct ot_address address;
	struct ot_bind request;
	OTResult error;

	memset(&address, 0, sizeof(address));
	address.family = OT_FAMILY_INET;
	address.port = port;
	memset(&request, 0, sizeof(request));
	request.address.maximum = sizeof(address);
	request.address.length = sizeof(address);
	request.address.data = &address;
	request.queue_length = queue_length;
	error = p_OTBind(endpoint, port ? &request : NULL, NULL);
	if (error)
		platform_log("network: Open Transport gives no port %u (error %ld)", port, error);
	return !error;
}

/* Open Transport is opened the first time a socket is */
static int ot_start(void)
{
	ConnectionID client_util, client, internet;
	SymClass symbol_class;
	Str255 error_name;
	Ptr address;
	long present = 0, error;

	if (ot.tried)
		return ot.ready;
	ot.tried = 1;
	if (Gestalt('otan', &present) != noErr || !(present & OT_PRESENT) || !(present & OT_TCP_PRESENT))
	{
		platform_log("network: no Open Transport with TCP/IP; playing on this Mac alone");
		return 0;
	}
	if (GetSharedLibrary((ConstStr63Param)"\pOTClientUtilLib", 'pwpc', 1, &client_util, &address, error_name) != noErr ||
		GetSharedLibrary((ConstStr63Param)"\pOTClientLib", 'pwpc', 1, &client, &address, error_name) != noErr ||
		GetSharedLibrary((ConstStr63Param)"\pOTInetClientLib", 'pwpc', 1, &internet, &address, error_name) != noErr)
	{
		platform_log("network: Open Transport's libraries are not there; playing on this Mac alone");
		return 0;
	}
#define X(library, type, name, parameters) \
	{ \
		static const char text[] = #name; \
		Str255 pascal_name; \
		pascal_name[0] = sizeof(text) - 1; \
		memcpy(pascal_name + 1, text, sizeof(text) - 1); \
		if (FindSymbol(library, pascal_name, &address, &symbol_class) != noErr) \
		{ \
			platform_log("network: Open Transport has no %s; playing on this Mac alone", text); \
			return 0; \
		} \
		p_##name = (type (*) parameters)address; \
	}
	OT_FUNCTIONS(X)
#undef X
	ot.client.first = ot.first;
	ot.client.second = ot.second;
	error = p_InitOpenTransportPriv(OT_INITIALIZE, &ot.client);
	if (error)
	{
		platform_log("network: Open Transport does not start (error %ld); playing on this Mac alone", error);
		return 0;
	}
	ot.ready = 1;
	return 1;
}

/* everything closed: before the game quits, however it does */
void macos9_net_stop(void)
{
	int index;

	if (!ot.ready)
		return;
	ot.ready = 0;
	for (index = 0; index < MAXIMUM_STREAMS; index++)
	{
		if (ot.streams[index].state != _stream_free)
			ot_close(ot.streams[index].endpoint);
	}
	for (index = 0; index < MAXIMUM_PORTS; index++)
		ot_close(ot.ports[index].endpoint);
	p_CloseOpenTransportPriv(&ot.client);
}

/* the machine's address, which it may get from the network only after a
while, and may change. TCP/IP is loaded by the first endpoint of it */
static void ot_ask_address(void)
{
	static struct ot_interface information;
	unsigned long now = TickCount();

	if (!ot_start() || (ot.asked_ticks && now - ot.asked_ticks < ADDRESS_TICKS))
		return;
	if (!ot.asked_ticks)
		ot_close(ot_open("udp"));
	ot.asked_ticks = now ? now : 1;
	memset(&information, 0, sizeof(information));
	if (p_OTInetGetInterfaceInfo(&information, OT_DEFAULT_INTERFACE) != noErr || !information.address)
		return;
	if (information.address != ot.address)
	{
		platform_log("network: this Mac is %lu.%lu.%lu.%lu", information.address >> 24, information.address >> 16 & 255,
			information.address >> 8 & 255, information.address & 255);
	}
	ot.address = (unsigned int)information.address;
	ot.broadcast = information.broadcast ? (unsigned int)information.broadcast :
		information.mask ? (unsigned int)(information.address | ~information.mask) : 0;
}

unsigned int web_net_machine_address(void)
{
	ot_ask_address();
	return ot.address;
}

unsigned int web_net_machine_broadcast(void)
{
	return ot.broadcast ? ot.broadcast : 0xFFFFFFFFu;
}

/* ---------- ports */

static struct ot_port *ot_port_find(int stream, unsigned short port)
{
	int index;

	for (index = 0; index < MAXIMUM_PORTS; index++)
	{
		if (ot.ports[index].endpoint && ot.ports[index].port == port && ot.ports[index].stream == stream)
			return &ot.ports[index];
	}
	return NULL;
}

void web_net_machine_port(int stream, unsigned short port, int open)
{
	struct ot_port *found = ot_port_find(stream, port);
	EndpointRef endpoint;
	int index;

	if (!open)
	{
		if (found)
		{
			p_OTUnbind(found->endpoint);
			ot_close(found->endpoint);
			found->endpoint = NULL;
		}
		return;
	}
	if (found || !ot_start())
		return;
	for (index = 0; index < MAXIMUM_PORTS && ot.ports[index].endpoint; index++)
		;
	if (index == MAXIMUM_PORTS || !(endpoint = ot_open(stream ? "tilisten,tcp" : "udp")))
		return;
	ot_set_option(endpoint, OT_LEVEL_IP, stream ? OT_IP_REUSE_ADDRESS : OT_IP_BROADCAST);
	if (!ot_bind_port(endpoint, port, stream ? LISTEN_QUEUE : 0))
	{
		ot_close(endpoint);
		return;
	}
	ot.ports[index].endpoint = endpoint;
	ot.ports[index].port = port;
	ot.ports[index].stream = stream;
}

static void ot_send_datagram(unsigned int address, const unsigned char *frame, int size)
{
	unsigned short source, destination;
	struct ot_port *port;
	struct ot_address to;
	struct ot_datagram datagram;

	memcpy(&source, frame + 5, 2);
	memcpy(&destination, frame + 7, 2);
	port = ot_port_find(0, source);
	if (!port)
	{
		/* (a socket never bound: its first datagram gave it the port) */
		web_net_machine_port(0, source, 1);
		if (!(port = ot_port_find(0, source)))
			return;
	}
	memset(&to, 0, sizeof(to));
	to.family = OT_FAMILY_INET;
	to.port = destination;
	to.host = address == 0xFFFFFFFFu ? web_net_machine_broadcast() : address;
	memset(&datagram, 0, sizeof(datagram));
	datagram.address.maximum = datagram.address.length = sizeof(to);
	datagram.address.data = &to;
	datagram.data.maximum = datagram.data.length = (unsigned long)(size - NET_FRAME_DATAGRAM_HEADER);
	datagram.data.data = (void *)(frame + NET_FRAME_DATAGRAM_HEADER);
	/* (one with no room is lost, as on any network; one refused earlier is
	told of now) */
	if (p_OTSndUData(port->endpoint, &datagram) == OT_LOOK && p_OTLook(port->endpoint) == OT_EVENT_DATAGRAM_ERROR)
	{
		p_OTRcvUDErr(port->endpoint, NULL);
		p_OTSndUData(port->endpoint, &datagram);
	}
}

static void ot_poll_datagrams(struct ot_port *port)
{
	int count;

	for (count = 0; count < DATAGRAMS_A_POLL && port->endpoint; count++)
	{
		struct ot_address from;
		struct ot_datagram datagram;
		unsigned long flags = 0;
		OTResult result;

		memset(&datagram, 0, sizeof(datagram));
		datagram.address.maximum = sizeof(from);
		datagram.address.data = &from;
		datagram.data.maximum = MAXIMUM_DATAGRAM;
		datagram.data.data = ot.data + NET_FRAME_DATAGRAM_HEADER;
		result = p_OTRcvUData(port->endpoint, &datagram, &flags);
		if (result == OT_LOOK && p_OTLook(port->endpoint) == OT_EVENT_DATAGRAM_ERROR)
		{
			p_OTRcvUDErr(port->endpoint, NULL);
			continue;
		}
		if (result != noErr)
			break;
		ot.data[0] = NET_FRAME_DATAGRAM;
		memcpy(ot.data + 1, &ot.address, 4);
		memcpy(ot.data + 5, &from.port, 2);
		memcpy(ot.data + 7, &port->port, 2);
		web_net_receive((unsigned int)from.host, 0, ot.data, (int)(NET_FRAME_DATAGRAM_HEADER + datagram.data.length));
	}
}

/* ---------- streams */

static struct ot_stream *ot_stream_new(void)
{
	int index;

	for (index = 0; index < MAXIMUM_STREAMS; index++)
	{
		if (ot.streams[index].state == _stream_free)
		{
			memset(&ot.streams[index], 0, sizeof(ot.streams[index]));
			return &ot.streams[index];
		}
	}
	return NULL;
}

static void ot_stream_free(struct ot_stream *stream)
{
	ot_close(stream->endpoint);
	while (stream->first)
	{
		struct ot_waiting *next = stream->first->next;

		free(stream->first->frame);
		free(stream->first);
		stream->first = next;
	}
	memset(stream, 0, sizeof(*stream));
}

/* a frame about a stream, to its socket */
static void ot_stream_tell(struct ot_stream *stream, int type, const void *data, int size)
{
	unsigned char *frame = ot.data;

	frame[0] = (unsigned char)(type | (stream->opened_here ? 0 : NET_FRAME_OPENER));
	frame[1] = (unsigned char)(stream->connection >> 24);
	frame[2] = (unsigned char)(stream->connection >> 16);
	frame[3] = (unsigned char)(stream->connection >> 8);
	frame[4] = (unsigned char)stream->connection;
	if (size && data != frame + NET_FRAME_STREAM_HEADER)
		memcpy(frame + NET_FRAME_STREAM_HEADER, data, (size_t)size);
	web_net_receive(stream->address, 1, frame, NET_FRAME_STREAM_HEADER + size);
}

/* its connection has gone (refused, reset): so does it */
static void ot_stream_lost(struct ot_stream *stream)
{
	p_OTRcvDisconnect(stream->endpoint, NULL);
	if (!stream->ended)
		ot_stream_tell(stream, NET_FRAME_CLOSE, NULL, 0);
	ot_stream_free(stream);
}

/* what waits goes, as much as is taken */
static void ot_stream_flush(struct ot_stream *stream)
{
	while (stream->first)
	{
		struct ot_waiting *waiting = stream->first;
		OTResult sent = p_OTSnd(stream->endpoint, waiting->frame + waiting->at, waiting->size - waiting->at, 0);

		/* (an error but for want of room is an event, which the poll sees) */
		if (sent <= 0)
			return;
		waiting->at += (unsigned long)sent;
		stream->waiting -= (unsigned long)sent;
		if (waiting->at < waiting->size)
			return;
		stream->first = waiting->next;
		if (!stream->first)
			stream->last = NULL;
		free(waiting->frame);
		free(waiting);
	}
	if (stream->state == _stream_closing)
	{
		p_OTSndOrderlyDisconnect(stream->endpoint);
		stream->state = _stream_closed;
		stream->closed_ticks = TickCount();
	}
}

/* the frames of the streams' sockets; the frame is kept (TRUE) or not */
static int ot_send_stream(unsigned int address, unsigned char *frame, int size)
{
	int type = frame[0] & ~NET_FRAME_OPENER;
	int opened_here = (frame[0] & NET_FRAME_OPENER) != 0;
	unsigned long connection = (unsigned long)frame[1] << 24 | (unsigned long)frame[2] << 16 |
		(unsigned long)frame[3] << 8 | frame[4];
	struct ot_stream *stream = NULL;
	int index;

	if (type == NET_FRAME_OPEN)
	{
		struct ot_address to;
		struct ot_call call;
		OTResult result;

		if (!(stream = ot_stream_new()))
			return 0;
		/* (one that does not open is told of from the next poll: its
		endpoint is none) */
		stream->state = _stream_connecting;
		stream->address = address;
		stream->connection = connection;
		stream->opened_here = 1;
		if (!(stream->endpoint = ot_open("tcp")))
			return 0;
		ot_set_option(stream->endpoint, OT_LEVEL_TCP, OT_TCP_NODELAY);
		memset(&to, 0, sizeof(to));
		to.family = OT_FAMILY_INET;
		memcpy(&to.port, frame + 7, 2);
		to.host = address;
		memset(&call, 0, sizeof(call));
		call.address.maximum = call.address.length = sizeof(to);
		call.address.data = &to;
		if (!ot_bind_port(stream->endpoint, 0, 0) ||
			((result = p_OTConnect(stream->endpoint, &call, NULL)) != noErr && result != OT_NO_DATA && result != OT_LOOK))
		{
			ot_close(stream->endpoint);
			stream->endpoint = NULL;
		}
		else if (result == noErr)
		{
			stream->state = _stream_open;
		}
		return 0;
	}
	for (index = 0; index < MAXIMUM_STREAMS; index++)
	{
		if (ot.streams[index].state != _stream_free && ot.streams[index].address == address &&
			ot.streams[index].connection == connection && ot.streams[index].opened_here == opened_here)
		{
			stream = &ot.streams[index];
		}
	}
	if (!stream || !stream->endpoint || stream->state >= _stream_closing)
		return 0;
	if (type == NET_FRAME_CLOSE)
	{
		if (stream->state == _stream_connecting)
		{
			p_OTSndDisconnect(stream->endpoint, NULL);
			ot_stream_free(stream);
			return 0;
		}
		stream->state = _stream_closing;
		ot_stream_flush(stream);
	}
	else if (type == NET_FRAME_DATA && size > NET_FRAME_STREAM_HEADER)
	{
		struct ot_waiting *waiting = malloc(sizeof(*waiting));

		if (!waiting)
			return 0;
		waiting->next = NULL;
		waiting->frame = frame;
		waiting->at = NET_FRAME_STREAM_HEADER;
		waiting->size = (unsigned long)size;
		if (stream->last)
			stream->last->next = waiting;
		else
			stream->first = waiting;
		stream->last = waiting;
		stream->waiting += (unsigned long)(size - NET_FRAME_STREAM_HEADER);
		if (stream->state == _stream_open)
			ot_stream_flush(stream);
		return 1;
	}
	return 0;
}

static void ot_poll_stream(struct ot_stream *stream)
{
	OTResult event;

	if (!stream->endpoint || stream->waiting > MAXIMUM_WAITING)
	{
		if (stream->endpoint)
			p_OTSndDisconnect(stream->endpoint, NULL);
		ot_stream_tell(stream, NET_FRAME_CLOSE, NULL, 0);
		ot_stream_free(stream);
		return;
	}
	event = p_OTLook(stream->endpoint);
	if (event == OT_EVENT_DISCONNECT)
	{
		ot_stream_lost(stream);
		return;
	}
	if (stream->state == _stream_connecting)
	{
		if (event != OT_EVENT_CONNECT || p_OTRcvConnect(stream->endpoint, NULL) != noErr)
			return;
		stream->state = _stream_open;
	}
	ot_stream_flush(stream);
	/* what came, as much as the socket has room for: the rest waits in Open
	Transport, and holds the other end back */
	while (!stream->ended)
	{
		unsigned long room = web_net_stream_room(stream->address, (unsigned int)stream->connection,
			!stream->opened_here);
		unsigned long flags = 0;
		OTResult received;

		if (stream->state >= _stream_closing)
			room = MAXIMUM_DATAGRAM;
		if (!room)
			break;
		received = p_OTRcv(stream->endpoint, ot.data + NET_FRAME_STREAM_HEADER,
			room < MAXIMUM_DATAGRAM ? room : MAXIMUM_DATAGRAM, &flags);
		if (received == OT_LOOK)
		{
			event = p_OTLook(stream->endpoint);
			if (event == OT_EVENT_ORDERLY_RELEASE)
			{
				p_OTRcvOrderlyDisconnect(stream->endpoint);
				stream->ended = 1;
				if (stream->state < _stream_closing)
					ot_stream_tell(stream, NET_FRAME_CLOSE, NULL, 0);
			}
			else if (event == OT_EVENT_DISCONNECT)
			{
				ot_stream_lost(stream);
				return;
			}
			break;
		}
		if (received <= 0)
			break;
		if (stream->state < _stream_closing)
			ot_stream_tell(stream, NET_FRAME_DATA, ot.data + NET_FRAME_STREAM_HEADER, (int)received);
	}
	if (stream->ended && stream->state == _stream_open && !stream->first)
	{
		/* (the socket knows it ended: this end's end, too) */
		stream->state = _stream_closing;
		ot_stream_flush(stream);
	}
	if (stream->state == _stream_closed && (stream->ended || TickCount() - stream->closed_ticks > CLOSING_TICKS))
		ot_stream_free(stream);
}

/* the connections a listening port is offered */
static void ot_poll_listener(struct ot_port *port)
{
	while (port->endpoint)
	{
		struct ot_address from;
		struct ot_call call;
		struct ot_stream *stream;
		unsigned char ports[4];
		OTResult result;

		memset(&call, 0, sizeof(call));
		call.address.maximum = sizeof(from);
		call.address.data = &from;
		result = p_OTListen(port->endpoint, &call);
		if (result == OT_LOOK)
		{
			/* (one offered has gone already) */
			if (p_OTLook(port->endpoint) != OT_EVENT_DISCONNECT)
				break;
			p_OTRcvDisconnect(port->endpoint, NULL);
			continue;
		}
		if (result != noErr)
			break;
		if (!(stream = ot_stream_new()) || !(stream->endpoint = ot_open("tcp")))
		{
			p_OTSndDisconnect(port->endpoint, &call);
			continue;
		}
		ot_set_option(stream->endpoint, OT_LEVEL_TCP, OT_TCP_NODELAY);
		result = p_OTAccept(port->endpoint, stream->endpoint, &call);
		if (result != noErr)
		{
			platform_log("network: a connection is not accepted (error %ld)", result);
			ot_close(stream->endpoint);
			stream->endpoint = NULL;
			if (result == OT_LOOK && p_OTLook(port->endpoint) == OT_EVENT_DISCONNECT)
				p_OTRcvDisconnect(port->endpoint, NULL);
			continue;
		}
		stream->state = _stream_open;
		stream->address = (unsigned int)from.host;
		stream->connection = ++ot.next_connection;
		memcpy(ports, &from.port, 2);
		memcpy(ports + 2, &port->port, 2);
		ot_stream_tell(stream, NET_FRAME_OPEN, ports, sizeof(ports));
	}
}

void web_js_net_send(unsigned int address, int reliable, unsigned char *frame, int size)
{
	(void)reliable;
	if (ot.ready)
	{
		if (frame[0] == NET_FRAME_DATAGRAM)
			ot_send_datagram(address, frame, size);
		else if (ot_send_stream(address, frame, size))
			return;
	}
	free(frame);
}

void web_net_machine_poll(void)
{
	int index;

	if (!ot.ready || ot.polling)
		return;
	ot.polling = 1;
	ot_ask_address();
	for (index = 0; index < MAXIMUM_PORTS; index++)
	{
		if (!ot.ports[index].endpoint)
			continue;
		if (ot.ports[index].stream)
			ot_poll_listener(&ot.ports[index]);
		else
			ot_poll_datagrams(&ot.ports[index]);
	}
	for (index = 0; index < MAXIMUM_STREAMS; index++)
	{
		if (ot.streams[index].state != _stream_free)
			ot_poll_stream(&ot.streams[index]);
	}
	ot.polling = 0;
}

#endif
