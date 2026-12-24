/*
HALO_BYTE_ORDER.H

Numbers in network byte order (an address, a port) for this machine, and the
other way: the bytes turned round on a little-endian machine, as they are on
a big-endian one.
*/

#ifndef __HALO_BYTE_ORDER_H
#define __HALO_BYTE_ORDER_H

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define HALO_NETWORK_LONG(value) ((unsigned long)(value))
#define HALO_NETWORK_SHORT(value) ((unsigned short)(value))
#else
#define HALO_NETWORK_LONG(value) ((unsigned long)__builtin_bswap32(value))
#define HALO_NETWORK_SHORT(value) ((unsigned short)__builtin_bswap16(value))
#endif

#endif /* __HALO_BYTE_ORDER_H */
