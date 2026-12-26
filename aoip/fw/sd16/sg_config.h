/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő */
/* Entries of the stored stream.set_config and the rule that says which streams the audio block takes. The same
 * rule serves the per-stream results of the reply (sg.c) and the programming (sg_config.c), so that LV1 is
 * never told something else than what is sent. */
#ifndef SG_CONFIG_H
#define SG_CONFIG_H
#include "sg.h"

#define ROUTED_RX_FLAGS    0x0380       /* stream_flags of a stream from or to a host driver (WavesProtocol) */

/* Walks through the entries of the stored set_config: the transmitted streams first, then the received ones. cfg_next_*() give the
 * address of the entry in `e` and its number of channels in `n`; they return 0 when there are none left or if it is malformed. */
struct cfg_it {
    const uint8_t *b; unsigned len, off;      /* the body, its length, the place of the next entry */
    unsigned ntx, nrx, i;                     /* streams that it sends, that it receives; entries read so far */
};
void cfg_begin(const sg_t *s, struct cfg_it *it);
int cfg_next_tx(struct cfg_it *it, const uint8_t **e, unsigned *n);
int cfg_next_rx(struct cfg_it *it, const uint8_t **e, unsigned *n);
void cfg_skip_tx(struct cfg_it *it);

/* What has been taken so far of the transmit streams, in the order of the set_config. */
struct tx_rule {
    const uint8_t *dst;         /* above 50 kHz: the only receiver of audio; 0: no such limit */
    unsigned taken, channels;
};
/* Starts the walk through the transmit streams of the stored set_config: nothing taken yet, and above 50 kHz the one
 * receiver of audio chosen among all of them. */
void tx_begin(const sg_t *s, struct tx_rule *r);
/* Whether the next transmit stream `e` (`n` channels) is taken; counts it if so. */
int tx_take(struct tx_rule *r, const uint8_t *e, unsigned n);
/* Whether the received stream `e` is taken, after `taken` others: a place left and a packet size that the audio block
 * knows. The caller counts. */
int rx_accepted(const uint8_t *e, unsigned taken);

#endif
