/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Packets that are nearly always the same, written as tables: a row of steps that gives fixed bytes, zeros and values put in between.
 * Every answer and record of arc.c and info.c that has no list in it comes from here, which is far smaller than code for each.
 *
 * Steps: 1 to 127: that many bytes follow and are copied; STENCIL_ZEROS(n), n up to 63: zeros; STENCIL_VALUE(at, n), n up to 63:
 * `n` bytes from offset `at` of the values; 0: the end. */
#ifndef STENCIL_H
#define STENCIL_H
#include "msg.h"

#define STENCIL_ZEROS(n)     (0x80 | (n))
#define STENCIL_VALUE(at, n) (0xc0 | (n)), (at)

/* Appends what `steps` says to `m`. */
void stencil_put(msg_t *m, const uint8_t *steps, const void *values);

#endif
