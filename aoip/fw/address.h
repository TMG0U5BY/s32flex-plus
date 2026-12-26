/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Our IPv4 address: found by itself (DHCP, else one of our own choice: net.c of the sd16 target), fixed by a controller, or fixed by the OUT
 * switch, and the restart of the network part. Stands between main.c and net.c.
 *
 * What a controller says is in force at once and until power-off, whatever the switch says. The address of the switch is only taken when nobody
 * has it, and given up when somebody else shows up with it: then ours is found by itself, until the cable has been out. */
#ifndef ADDRESS_H
#define ADDRESS_H
#include <stdint.h>

/* How the address was found. */
enum address_by { ADDRESS_ITSELF, ADDRESS_DHCP, ADDRESS_FIXED, ADDRESS_SWITCH };    /* the last two: by a controller, by the OUT switch */

/* What is in use beside net.ip, as it lies in a frame; `lease`: seconds left of a lease, else 0; `refused`: the OUT
 * switch wants its address, but somebody else has it. */
typedef struct { uint32_t mask, router, lease; enum address_by by; uint8_t refused; } address_t;
void address_now(address_t *a);

/* Fixes the address. Refused, with 0 and without a change: an address that no single host can have, a mask that is not in one piece or not
 * between /8 and /30, the first or last address of the net, a router outside of it (0: none). */
int address_fix(uint32_t ip, uint32_t mask, uint32_t router);
/* A controller wants the address to be found by itself. */
void address_free(void);
/* What the OUT switch said at power-up (dev.position), at the start and after "clear": on 17-24 the fixed address of address.c, else one that is
 * found by itself. */
void address_default(void);
/* A received frame that is not for udp.c: an ARP frame says whether somebody else has the address of the switch, or wants it too. */
void address_heard(const uint8_t *frame, unsigned len);

/* A restart of the network part, asked for at `ms`: a moment for the last answers, then 2 s as if the cable was out. Everything else goes
 * on: settings, subscriptions, gain, 48 V. */
void address_restart(uint32_t ms);
/* The link as the network part is to see it. */
int address_link(int link, uint32_t ms);

/* The periodic work of net.c, in place of net_tick(). Sends one frame at most. */
void address_tick(uint32_t ms, int link);

#endif
