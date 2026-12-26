/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Answers to the requests of a controller: names, channels, flows and properties of the unit (port 4440), and who we are
 * (port 8800). The codes 0x3000 to 0x3fff, about our outputs, are answered by rx_arc() (rx.h) in the packet begun here,
 * but for 0x3300 and those that give names (arc_set.c). A code on port 4440 that we do not know gets MSG_UNKNOWN, never silence. */
#ifndef ARC_H
#define ARC_H
#include "msg.h"
#include "udp.h"

/* Appends the block of 16 bytes that a list of channels refers to: rate and sample format. Shared with rx_arc(). Returns its
 * offset, which must be a multiple of 4. */
enum { ARC_FORMAT = 16 };
unsigned arc_format(msg_t *m);
/* Appends a list: the number of places, the number of items in them, here the same, and a place of `size` bytes for each, zeros.
 * Returns the offset of the first place. The caller fills them with msg_at16(), puts texts behind, and corrects the byte before
 * the first place if there are fewer items. */
unsigned arc_list(msg_t *m, unsigned items, unsigned size);

/* arc_set.c: the codes that change something, 0x1001, 0x1101, 0x2013, 0x3001 and 0x3401. arc_set() carries one out, all of it or nothing,
 * appends the content of its answer to `m` and returns the result; whoever watches us is told by a record (info.h). */
int arc_sets(unsigned op);
unsigned arc_set(msg_t *m, unsigned op, const uint8_t *req, unsigned len);

/* A request on port 4440 or 8800. Always answers one that is whole, but for codes on port 8800 other than 0x1001: returns 1 if it
 * sent. */
int arc_request(const udp_in_t *in, uint32_t ms);

#endif
