/*
NET_OT.H

Between the game's sockets (port/web/src/web_net.c, built with
WEB_NET_MACHINE) and the machine's own network (net_ot.c). Addresses and
ports are in network byte order.
*/

#ifndef NET_OT_H
#define NET_OT_H

/* the frames, as web_net.c has them (it describes them) */
enum
{
	NET_FRAME_DATAGRAM = 1,
	NET_FRAME_OPEN,
	NET_FRAME_DATA,
	NET_FRAME_CLOSE,

	NET_FRAME_OPENER = 0x80,
	NET_FRAME_DATAGRAM_HEADER = 9,
	NET_FRAME_STREAM_HEADER = 5,
};

/* the machine's address, and its network's broadcast address; 0: it has
none (yet) */
unsigned int web_net_machine_address(void);
unsigned int web_net_machine_broadcast(void);
/* a socket has a port to receive at (a datagram's when it is bound, a
stream's when it listens), or has it no longer */
void web_net_machine_port(int stream, unsigned short port, int open);
/* takes what has come: called with no lock of the sockets' held */
void web_net_machine_poll(void);

/* web_net.c's */
void web_net_receive(unsigned int from, int reliable, const unsigned char *frame, int size);
/* the room a stream's socket has for what comes to it */
unsigned int web_net_stream_room(unsigned int from, unsigned int connection, int sender_opened);

/* everything closed, before the game quits */
void macos9_net_stop(void);

#endif
