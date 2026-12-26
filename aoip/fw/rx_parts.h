/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* What the files of the receive side share among themselves (rx.h says who does what). Nobody else includes this. */
#ifndef RX_PARTS_H
#define RX_PARTS_H
#include "rx.h"

/* ---- rx.c */
/* Subscribes output `out` (from 0) to `channel` of `unit`, or ends its subscription if `channel` is empty. The same one again
 * leaves a flow that works alone, and tries at once if it waits. */
void rx_set(unsigned out, const char *channel, const char *unit, uint32_t ms);
/* The flow of output `o` has ended: search again, at once for `why` = 0 or if there was audio, else after a pause that
 * grows. */
void rx_again(rx_out_t *o, unsigned why, uint32_t ms);
/* Output `o` has audio. */
void rx_runs(rx_out_t *o);

/* What a controller shows for an output without audio; the codes of real units. */
enum rx_status {
    WHY_UNRESOLVED = 0x01, WHY_IN_PROGRESS = 0x08, WHY_NO_CONNECTION = 0x0f, WHY_FORMAT = 0x10, WHY_NO_RX = 0x12,
    WHY_NO_TX = 0x14, WHY_TX_FAIL = 0x15
};

/* ---- rx_find.c */
/* The record of a channel or of a multicast bundle, as far as we need it. */
enum { REC_ID, REC_NCHAN, REC_RATE, REC_FPP, REC_LATENCY, REC_PORT0, REC_GROUP, REC_NUMBERS };
typedef struct {
    uint32_t v[REC_NUMBERS];             /* 0: not in the record. REC_PORT0 and REC_GROUP: address of the bundle */
    uint16_t port;                       /* of the service, for requests */
    uint8_t  bits24;                     /* 24 bit samples are possible */
    uint8_t  pos;                        /* the channel is number `pos` in the multicast bundle `bundle`; 0: in none */
    char     bundle[6];
} rx_rec_t;
/* Asks for the record of `name` of `unit`: a channel, or the number of a bundle. Always sends. */
void rx_ask(const char *name, const char *unit, int bundle);
/* The record of the same in the response `in`: RX_THERE if it is there, in `r`. If not: RX_OTHERS if the response has other
 * records of channels or bundles of `unit`, else RX_NOT_THERE: then it has nothing for anybody who waits for that unit, which is
 * what most responses on a network are, and the caller need not read it again for each of them. */
enum { RX_NOT_THERE, RX_THERE, RX_OTHERS };
int rx_read(const udp_in_t *in, const char *name, const char *unit, int bundle, rx_rec_t *r);

/* ---- rx_flow.c */
#define RX_ASK_SLOTS 4                   /* channels in a unicast flow: real receivers ask for no more */
enum flow_state { FLOW_OFF, FLOW_NEW, FLOW_ASKED, FLOW_ON, FLOW_STOP };
/* A receive flow. Its number is its place in the table, which fixes its UDP port. */
typedef struct {
    uint32_t ip, group;                  /* of the sender; multicast group, 0: unicast */
    uint32_t next, heard;                /* time of the next step, and of the last audio, ms */
    uint16_t port, from;                 /* of the sender: for requests; where the audio comes from, 0: not seen yet */
    uint16_t id[RX_ASK_SLOTS];           /* unicast: its channel in each slot, 0: silence */
    uint16_t number, count;              /* of our last request; packets when last looked at */
    uint8_t  mac[6], handle[6];          /* handle: what the sender calls this flow */
    uint8_t  state;                      /* enum flow_state */
    uint8_t  slots, samples, latency;    /* per packet; least latency of the outputs, in samples */
    uint8_t  tries;
    uint8_t  owned, changed, done;       /* `handle` is valid; `id` differs from what the sender has; it has confirmed the end */
    uint8_t  twice;                      /* the sender may have made two flows of one request. The one without a known handle cannot be
                                            changed, so both must end before other channels come */
    uint8_t  place;                      /* index in the table */
} rx_flow_t;
extern rx_flow_t rx_flow[RX_FLOWS];

/* Finds a place for output `o` in a flow that carries channel `id` of the sender (unicast) or position `id` of the bundle:
 * one that runs, or a new one. `want`: ip, mac, group, port, slots, samples and latency of it. Returns 0 if all places are taken. */
int rx_join(rx_out_t *o, const rx_flow_t *want, unsigned id, uint32_t ms);
/* Output `o` gets its audio from flow `p`, or will. */
int rx_uses(const rx_out_t *o, const rx_flow_t *p);
/* Output `o` needs its flow no longer. */
void rx_leave(rx_out_t *o, uint32_t ms);
/* The next step of one flow. Returns 1 if it sent. */
int rx_flow_tick(uint32_t ms);
/* All flows end; the latency is written again. */
void rx_flow_reset(uint32_t ms);

#endif
