/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* The packet builder that every answer and every record goes through, and the 10-byte header of the control requests on
 * the ports 4440, 4455 and 8800, all big-endian:
 *
 *   0 version | 2 length, header included | 4 number | 6 request code | 8 result: 0 in a request, 1 done, else see below
 *
 * Offsets inside a packet count from its first byte, so with the header. A packet that would grow past PKT_MAX is cut there
 * and never written past its end; msg_full() says so. */
#ifndef MSG_H
#define MSG_H
#include <stdint.h>

#define PKT_MAX    800                   /* UDP payload that we send at most */
#define MSG_HEAD   10

enum {
    MSG_OK = 1, MSG_MORE = 0x8112,       /* done; done, and there are more items: ask again from the next one */
    MSG_UNKNOWN = 0x0022                 /* what real units answer to a code that they do not know */
};

typedef struct { uint8_t *p; unsigned n; } msg_t;

/* Reading: big-endian, no alignment needed. */
static inline unsigned rd16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }
static inline uint32_t rd32(const uint8_t *p) { return (uint32_t)rd16(p) << 16 | rd16(p + 2); }

/* Length that the header of a request gives, 10 at least; 0: it is no request, or not all of it is in the `len` bytes. */
unsigned msg_request(const uint8_t *req, unsigned len);
/* Starts an empty packet at udp_data() (udp.h). */
void msg_start(msg_t *m);
/* Starts the answer to `req`: its version, number and code again. */
void msg_answer(msg_t *m, const uint8_t *req);
/* Appends the lowest `bytes` bytes of `v`, 1 to 4, the highest of them first. */
void msg_put(msg_t *m, uint32_t v, unsigned bytes);
/* Appends `n` bytes; `s` = 0: zeros. */
void msg_bytes(msg_t *m, const void *s, unsigned n);
/* Appends a text with its final zero. Returns its offset. */
unsigned msg_text(msg_t *m, const char *s);
/* Appends zeros up to a multiple of 4, where the 32-bit values of a record belong. */
void msg_align(msg_t *m);
/* Puts 16 or 32 bits in place at offset `at`. */
void msg_at16(msg_t *m, unsigned at, unsigned v);
void msg_at32(msg_t *m, unsigned at, uint32_t v);
/* Closes a packet with the 10-byte header: length and result. Returns the length to send. */
unsigned msg_end(msg_t *m, unsigned result);
/* The packet has reached PKT_MAX: something may be missing. */
static inline int msg_full(const msg_t *m) { return m->n >= PKT_MAX; }

/* The text at offset `at` of a received packet of `len` bytes, copied into `d` with a final zero, NAME_MAX_LEN bytes at most
 * (device.h). Offset 0 or an offset or text outside of the packet gives an empty one. Returns its length. */
unsigned msg_copy_text(char *d, const uint8_t *req, unsigned len, unsigned at);

#endif
