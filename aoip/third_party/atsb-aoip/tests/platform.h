/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* The unit as the modules see it, for tests on the computer: what they send and write to the audio block is noted here instead of
 * leaving. Nothing goes on a network. */
#ifndef PLATFORM_H
#define PLATFORM_H
#include "msg.h"
#include "udp.h"

#define SENT_MAX 128

/* A datagram that a module has sent. */
typedef struct {
    uint8_t  mac[6];                     /* zeros for a group */
    uint32_t ip; uint16_t port, from;
    unsigned len; uint8_t data[PKT_MAX];
} sent_t;
extern sent_t sent[SENT_MAX];
extern unsigned sent_n;                  /* a test sets it back to 0 */

/* The last value written to each register of the audio block, and what a read gives. */
extern uint32_t aud_wrote[32], aud_reads[32];
extern unsigned aud_writes;              /* number of writes */
/* Called at each write if set, for tables that share a register. */
extern void (*aud_hook)(unsigned n, uint32_t v);

/* A datagram as a module receives it, from a unit whose Ethernet address ends with the last byte of `ip`. */
udp_in_t from(uint32_t ip, unsigned port, unsigned at, const uint8_t *data, unsigned len);
/* Fills the buffer of udp_data() with noise: whoever counts on its old content fails. */
void udp_dirty(void);

#endif
