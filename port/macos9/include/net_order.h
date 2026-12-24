/*
NET_ORDER.H

The netcode's messages between this machine's byte order and the wire's
(net_order.c). A build whose order is the wire's has none of it.
*/

#ifndef __NET_ORDER_H
#define __NET_ORDER_H
#pragma once

#ifdef HALO_BIG_ENDIAN

struct network_game;

/* a message of the distributed netcode (its message header is not touched),
turned where it lies: to the wire's order, or from it */
void net_order_message(void *message, long size, boolean to_wire);
/* a game's advertisement, either way */
void net_order_advertisement(void *advertisement);
/* the game's settings */
void net_order_game(struct network_game *game, boolean to_wire);

#endif

#endif // __NET_ORDER_H
