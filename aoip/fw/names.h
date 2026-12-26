/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* The names that a controller gives: of the unit (dev.name), of the 32 inputs and of the 16 outputs. Which are right, that no two are
 * the same, and that those who knew an old one hear of the change (mdns.c). A name that was never given is the default of device.h. */
#ifndef NAMES_H
#define NAMES_H
#include "device.h"

/* Channels are counted through: inputs from 0, outputs from NAMES_OUT. */
enum { NAMES_IN = 0, NAMES_OUT = TX_CHANNELS };

/* Name of channel `ch`; the default is written to `own`, 3 bytes. */
const char *names_label(unsigned ch, char *own);
/* Somebody has given channel `ch` a name. */
int names_given(unsigned ch);

/* Calls the unit `name`: letters, digits and "-", none of these at an end. Empty: the default. Returns 0 if it cannot be one: then
 * nothing has changed. */
int names_unit(const char *name);

/* A list of names in the request `req` of `len` bytes: `n` items of `size` bytes from offset `at` on, each with a channel, counted from 1, at
 * `channel` and the offset of its text in the last two bytes; no offset or an empty text: the default. `base`: NAMES_IN or NAMES_OUT.
 * All of them or none: returns 0, and nothing has changed, if one of them is no channel or no name, or two channels would have the same. */
struct names_list { unsigned base, at, n, size, channel; };
int names_list(const struct names_list *l, const uint8_t *req, unsigned len);

/* All names are the defaults again. */
void names_clear(void);

#endif
