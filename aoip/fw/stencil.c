/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Packets written as tables. See stencil.h. */
#include "stencil.h"

void stencil_put(msg_t *m, const uint8_t *steps, const void *values)
{
    for (unsigned s; (s = *steps++); ) {
        unsigned n = s & 63;
        if (s < 128) { msg_bytes(m, steps, s); steps += s; }
        else if (s < 192) msg_bytes(m, 0, n);
        else msg_bytes(m, (const uint8_t *)values + *steps++, n);
    }
}
