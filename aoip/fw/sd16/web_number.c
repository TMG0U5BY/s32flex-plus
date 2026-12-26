/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* A number in the fixed width that the JSON of the web page needs (web_state.h). In a file of its own because every firmware of the
 * SD16 writes its numbers with it, whatever its fields are. No division: the processor has none. */
#include "web_state.h"

void web_number(uint8_t *d, int n, unsigned width)
{
    static const uint32_t power[7] = { 1, 10, 100, 1000, 10000, 100000, 1000000 };
    unsigned u = (unsigned)(n < 0 ? -n : n), begun = 0;
    uint8_t *sign = d;
    while (width--) {
        unsigned c = '0';
        if (!width) c += u;              /* the last digit is what is left: half of all digits here */
        else for (; u >= power[width]; u -= power[width]) c++;
        begun |= c - '0';
        if (!begun && width) { c = ' '; sign = d; }
        *d++ = (uint8_t)c;
    }
    if (n < 0) *sign = '-';
}
