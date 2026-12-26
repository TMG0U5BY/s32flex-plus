/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Names in DNS messages, for the answers of mdns.c and the search of rx.c. In a message a name is a row of labels, each with
 * its length in front, and may go on elsewhere in the message (compression); in the program it is a text with dots. */
#ifndef DNS_H
#define DNS_H
#include <stdint.h>

enum { DNS_HEAD = 12 };                  /* bytes before the first question */
enum { DNS_A = 1, DNS_PTR = 12, DNS_TXT = 16, DNS_SRV = 33, DNS_ANY = 255 };

/* A small letter for a capital one: names differ by more than that. In place: a call for each letter made our longest packet cost 4 ms more. */
__attribute__((always_inline)) static inline unsigned dns_lower(unsigned c) { return c - 'A' < 26u ? c + 32 : c; }
/* Offset behind the name that starts at `at` in the message `m` of `len` bytes; 0: damaged. */
unsigned dns_skip(const uint8_t *m, unsigned len, unsigned at);
/* The name at `at` is `text`, capital letters or not. A damaged one is no name. */
int dns_is(const uint8_t *m, unsigned len, unsigned at, const char *text);
/* Offset of `text` where it ends the first label of the name at `at`, capital letters or not; 0: the label does not end with it, or
 * is damaged. The byte before that offset is the length of the label if `text` is all of it. One look that tells whose a name
 * is, before anything is compared in full. */
unsigned dns_label_ends(const uint8_t *m, unsigned len, unsigned at, const char *text);
/* Writes `text` without compression at `d`, its end included. Returns the bytes written, strlen(text) + 2 for a text without
 * empty labels. */
unsigned dns_put(uint8_t *d, const char *text);

#endif
