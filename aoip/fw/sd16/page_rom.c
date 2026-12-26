/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* The web page beside the program. See page_rom.h. */
#include "page_rom.h"
#include "hal.h"

uint32_t page_beside(unsigned i)
{
    uint32_t w = 0;
    for (const volatile uint32_t *p = PAGE_NIBBLES + 8 * i, *end = p + 8; p < end; ) w = w >> 4 | *p++;
    return w;
}
