/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Messages of PTPv1 (IEEE 1588-2002), the network clock: reading them and writing ours, as a follower and as a leader.
 * No I/O and no state. The layouts are checked against a capture of a real leader (tests/test_ptp1.c). */
/* The exchange that everything here serves, times in samples of the leader and of ours:
 *
 *   leader                    we
 *   t1 Sync        ------>    t2 noted by the gateware (eth_rxq.v)
 *      Follow_Up   ------>       brings t1, more exact than the Sync could
 *   t4             <------    t3 Delay_Req, noted by the gateware when it leaves (soc.v)
 *      Delay_Resp  ------>       brings t4
 *
 *   difference of the clocks = ((t2 - t1) - (t4 - t3)) / 2       way through the network = ((t2 - t1) + (t4 - t3)) / 2
 *
 * follow.c does not compute it from single messages: it takes the best of many, since any one may have waited in a switch. */
#ifndef PTP1_H
#define PTP1_H
#include <stdint.h>

#define PTP1_LEN_MAX 124                 /* UDP payload of a Sync or Delay_Req, the longest ones */

/* In the order of the control field, which starts at 0. */
enum ptp1_kind { PTP1_NONE, PTP1_SYNC, PTP1_DELAY_REQ, PTP1_FOLLOW_UP, PTP1_DELAY_RESP };

/* How good we say that our clock is, 1 to 254, 1 the best: the worst that may lead. The real units seen say 0x99 to 0x9b, and one that
 * must never lead says 255. */
#define PTP1_STRATUM 254

#define PTP1_PREFERRED 77                /* byte of a Sync: 1, the clock that leads is preferred. ptp1_write() says 0 */

/* One message, reduced to what the clock needs. */
typedef struct {
    uint8_t  kind;                       /* enum ptp1_kind */
    uint8_t  two_step;                   /* Sync: the exact time comes in a Follow_Up */
    uint16_t seq;                        /* number of the Sync or of the Delay_Req that this belongs to */
    uint8_t  source[8];                  /* address and port of the sender */
    uint32_t sec, ns;                    /* time stamp of the leader */
    uint8_t  rank[8];                    /* Sync: the clock that leads the network, compared byte by byte, the lowest wins: 0 for one that is
                                            preferred, its stratum, its address */
} ptp1_msg_t;

/* Reads a UDP payload. Returns the kind; PTP1_NONE for anything damaged, foreign, sent by us (`mac`) or, for a
 * Delay_Resp, meant for another follower. */
int ptp1_parse(const uint8_t *p, unsigned len, const uint8_t mac[6], ptp1_msg_t *m);

/* Writes our message of the kind `kind` with the number `seq` and the time `sec`, `ns` (none in a Delay_Req) at `p`, PTP1_LEN_MAX bytes
 * at most. `req`: the Delay_Req that a Delay_Resp answers. Returns the length of the payload. */
unsigned ptp1_write(uint8_t *p, unsigned kind, const uint8_t mac[6], uint16_t seq, uint32_t sec, uint32_t ns, const ptp1_msg_t *req);

#endif
