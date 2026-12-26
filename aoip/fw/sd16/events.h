/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* What happened to the unit, for the web page: the last 24 events in RAM, lost at power-off. Reading them clears nothing.
 *
 * The record, little-endian, always EVENTS_LEN bytes:
 *    0  u32  milliseconds since start-up, now
 *    4  24 entries of 8 bytes, the oldest first, empty ones (kind 0) before them:
 *            u32  milliseconds since start-up when it began
 *            u8   kind, below
 *            u8   detail, by kind
 *            u8   how many, stops at 255
 *            u8   seconds from the first to the last of them. 255: that or up to 2 s more; the entry is closed then, and what
 *                 follows starts another one */
#ifndef EVENTS_H
#define EVENTS_H
#include <stdint.h>

enum event_kind {
    EV_START = 1,        /* the mode is known: 2 normal, 3 safe */
    EV_LINK,             /* link of a port: bit 0 there, bit 1 port B */
    EV_CLOCK,            /* clock: 0 no master, 1 locked to one, 2 synchronising, 3 we are the master */
    EV_RATE,             /* sample rate, in kHz without its fraction */
    EV_DAMAGED,          /* audio packets damaged on the way */
    EV_GAP,              /* an output ran out of samples */
    EV_LOST,             /* packets lost or late; received stream 0 to 3 */
    EV_SILENCE,          /* digital silence inside good packets; bit per output 1 to 8 */
    EV_CLIP,             /* full scale; channel, inputs 0 to 15, outputs 16 to 27 */
    EV_48V,              /* 48 V asked for on input (bits 3:0), bit 7: on */
    EV_QUEUE,            /* control frames lost: the receive queue was full */
    EV_SILENCE_AES,      /* as EV_SILENCE; bit per output 9 to 12 */
    EV_PORT,             /* change-over: the port now in use, 0 A, 1 B */
};

#define EVENTS_N    24
#define EVENTS_LEN  (4 + 8 * EVENTS_N)

/* Notes `n` events of a kind (none if 0). They are added to an entry of the same kind and detail whose last event is less than
 * 2 to 3 s old (that is kept in whole seconds): a fault that goes on is one line, not a list that pushes out the rest. */
void event_note(unsigned kind, unsigned detail, unsigned n, uint32_t ms);
/* Empties the log. */
void events_clear(void);
/* Writes the record. */
void events_record(uint8_t *d, uint32_t ms);

#endif
