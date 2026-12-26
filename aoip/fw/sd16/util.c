/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő */
/* The few functions of a C library that the program uses, and the console. See util.h. The memory functions are for the soft processor
 * only: on the host, the tests have those of the system. */
#include "util.h"

#ifdef __riscv
void *memcpy(void *d, const void *s, size_t n)
{
    uint8_t *a = d; const uint8_t *b = s;
    while (n--) *a++ = *b++;
    return d;
}
void *memset(void *d, int c, size_t n)
{
    uint8_t *a = d;
    while (n--) *a++ = (uint8_t)c;
    return d;
}
int memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *x = a, *y = b;
    for (; n--; x++, y++) if (*x != *y) return *x - *y;
    return 0;
}
size_t strlen(const char *s)
{
    size_t n = 0;
    while (s[n]) n++;
    return n;
}
#endif

void con_puts(const char *s) { while (*s) con_putc(*s++); }
void con_hex(uint32_t v, int digits)
{
    while (digits--) con_putc("0123456789abcdef"[(v >> (4 * digits)) & 15]);
}
void con_mac(const uint8_t *m)
{
    for (int i = 0; i < 6; i++) { if (i) con_putc(':'); con_hex(m[i], 2); }
}
