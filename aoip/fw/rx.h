/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Our outputs, fed by others: what each one is subscribed to, the search for the sender (mDNS), the request for a flow or the
 * way into a multicast group, the signs of life that keep it, and the programming of the gateware. The parts:
 *   rx.c         the outputs: subscriptions, the pace of the search
 *   rx_find.c    question and answer of the search
 *   rx_flow.c    the flows: request, change, end, signs of life, gateware
 *   rx_arc.c     what a controller asks and orders about them
 *
 * Nothing is kept over a power cycle in this version: a controller has to patch again. */
/* From a patch to sound, in the order in which it happens:
 *   1. a controller says "output 3 plays channel Vox of unit Stage" (rx_arc.c, port 4440)
 *   2. we ask by mDNS where that channel is, and get address, port and what the sender can do (rx_find.c)
 *   3. we ask the sender for a flow to our UDP port 14336 + n (rx_flow.c, its port 4455); for multicast we join the group instead (igmp.c)
 *   4. the gateware is told which flow and which slot the output plays (aud_rx_flow(), aud_output())
 *   5. a sign of life four times a second keeps the flow; without packets it starts again at 2
 * Nothing in it depends on the FPGA but step 4. */
#ifndef RX_H
#define RX_H
#include "device.h"
#include "msg.h"
#include "udp.h"

#define RX_FLOWS   8                     /* one per output in the worst case; outputs with the same sender share */
#define RX_SLOTS   8                     /* channels in a packet that we can read */

enum rx_state {
    RX_FREE,                             /* no subscription */
    RX_SEARCH,                           /* the sender does not answer the search */
    RX_ASK,                              /* found: flow asked for, or group joined; no audio yet */
    RX_RUN,                              /* audio comes */
    RX_REFUSED                           /* no answer, no audio, refused, or a format that is not ours (`why`): tried again later */
};

/* One output. */
typedef struct {
    char    channel[NAME_MAX_LEN], unit[NAME_MAX_LEN];   /* the channel subscribed to, and the unit that has it */
    uint8_t state;                       /* enum rx_state */
    uint8_t flow, slot;                  /* where its samples are, from RX_ASK on */
    uint8_t why;                         /* what went wrong last, as a controller is told (rx_parts.h), 0: nothing yet */
    /* The search, for rx.c alone. */
    uint8_t place;                       /* index in the table */
    uint8_t tries;                       /* questions for the channel since the last audio */
    uint8_t pos, asked, single;          /* place in the multicast bundle; its record has been asked for; it is none that we can read */
    char    bundle[6];                   /* the bundle that has the channel, empty: none */
    uint32_t next;                       /* time of the next question, ms */
} rx_out_t;
extern rx_out_t rx_out[RX_CHANNELS];
/* Counts every change of a subscription or of its state, wraps: a controller reads the outputs again after a record of type
 * 0x0102 (docs/protocol-notes.md), which info.c may send when this has moved. */
extern uint8_t rx_changes;
/* So many samples behind the network the outputs play: dev.latency_ns, or more if the packets or the record of a sender in use need it. */
extern uint32_t rx_latency;

/* The part of a request on port 4440 that is about our outputs, code `op` 0x3000 to 0x3fff: appends the content of the answer
 * to `m` and returns the result code (msg.h). `req`: the whole request, `len` bytes, 10 at least. */
unsigned rx_arc(msg_t *m, unsigned op, const uint8_t *req, unsigned len, uint32_t ms);
/* An mDNS response of another unit, on port 5353. */
void rx_mdns(const udp_in_t *in, uint32_t ms);
/* The answer to one of our requests, on PORT_RX_CONTROL. */
void rx_reply(const udp_in_t *in, uint32_t ms);
/* The next step of the subscriptions: one question, request or sign of life at most. Returns 1 if it sent. */
int rx_tick(uint32_t ms);
/* All subscriptions end. */
void rx_clear(uint32_t ms);
/* Our address has changed, or the link was away: the flows end, the subscriptions stay and are searched for again. */
void rx_reset(void);

#endif
