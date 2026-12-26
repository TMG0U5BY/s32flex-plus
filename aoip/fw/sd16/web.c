/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* HTTP requests and answers. See web.h. */
#include "web.h"
#include "events.h"
#include "net.h"
#include "page_rom.h"
#include "util.h"
#include "web_api.h"
#include "web_page.h"                    /* made by pack_page.py: page_rest, PAGE_LEN */
#include "web_state.h"

static char w_line[WEB_LINE + 1];        /* start of the first line, a zero behind it: all that must be told apart */
static uint8_t w_n;                      /* bytes kept there, WEB_LINE once the first line is over */
static uint8_t w_blank;                  /* nothing but CR since the last line feed */
static uint8_t w_at;                     /* place in a header line: 0 to 4 in "host:", H_VALUE behind it, H_OTHER in any other line */
static uint8_t w_host;                   /* what the Host lines held: HOST_DIGITS, HOST_NAME, both or nothing */
static uint16_t w_code;                  /* of the answer, 0: the request has not been carried out yet */
enum { H_VALUE = 5, H_OTHER };
enum { HOST_DIGITS = 1, HOST_NAME = 2 };
#define PAGE_PART 192                    /* bytes in a segment of the page: to put them together takes longer than to send them */

void web_request(void) { memset(w_line, 0, sizeof w_line); w_n = 0; w_blank = 0; w_at = H_OTHER; w_host = 0; w_code = 0; }

/* This loop is half of what a frame costs, so no byte may cost much more than another, whatever a hostile request is made of: lines of one
 * character, TABs, a Host without end (measured in the scenario web of tests/sim). So each byte is read once, and the long runs, a Host
 * and the rest of any other line, have loops of their own. */
static inline int is_text(unsigned c) { return c >= ' ' || c == '\t'; }
int web_feed(const uint8_t *p, unsigned n)
{
    static const char name[5] = { 'h', 'o', 's', 't', ':' };
    const uint8_t *const end = p + n;
    unsigned have = w_n, blank = w_blank, at = w_at, host = w_host;
    int whole = 0;
    while (p != end) {
        unsigned c = *p++;
        while (is_text(c)) {
            blank = 0;
            if (at < H_VALUE) {
                at = (c | 0x20) == (uint8_t)name[at] ? at + 1 : H_OTHER;
                if (p == end) goto out;
                c = *p++;
            } else if (at == H_VALUE) do {
                if (c - '.' <= ':' - '.') host |= HOST_DIGITS;                  /* also '/', which no Host has */
                else if (c != ' ') host |= HOST_NAME;
                if (p == end) goto out;
                c = *p++;
            } while (is_text(c));
            else do {
                if (have < WEB_LINE) w_line[have++] = (char)c;
                if (p == end) goto out;
                c = *p++;
            } while (is_text(c));
        }
        if (c == '\n') {
            if (blank) { whole = 1; break; }     /* the empty line after the headers */
            blank = 1; have = WEB_LINE; at = 0;
        } else if (c != '\r') { w_line[0] = 0; host = HOST_DIGITS; whole = 1; break; }     /* no HTTP: answered at once, with 404 */
    }
out:
    w_n = (uint8_t)have; w_blank = (uint8_t)blank; w_at = (uint8_t)at; w_host = (uint8_t)host;
    return whole;
}

enum { R_CHANGE = 0, R_PAGE = ' ', R_STATE = 's', R_DETAILS = 'd', R_EVENTS = 'e' };
/* What the first line asks for: the letter behind the slash. */
static unsigned web_asked(void)
{
    unsigned c = (unsigned)w_line[5];
    if (memcmp(w_line, "GET /", 5)) return R_CHANGE;
    /* Anything else is left to web_api(), which does not know it. */
    return c == R_PAGE || (w_line[6] == ' ' && (c == R_STATE || c == R_DETAILS || c == R_EVENTS)) ? c : R_CHANGE;
}

void web_answer(unsigned part, struct web_part *out, uint32_t ms)
{
    unsigned what = web_asked();
    if (!w_code) w_code = (uint16_t)(w_host != HOST_DIGITS ? 403 : what ? 200 : web_api(w_line, ms));
    if (w_code == 200 && what == R_PAGE) {
        unsigned left = PAGE_LEN - PAGE_PART * part, at = PAGE_PART / 4 * part;
        out->last = left <= PAGE_PART; out->len = out->last ? left : PAGE_PART;
        out->data = net.buf + 13;
        for (unsigned i = 0; 4 * i < out->len + 2; i++, at++) {
#if PAGE_BESIDE > 0
            net.buf[13 + i] = at < (unsigned)PAGE_BESIDE ? page_beside(at) : page_rest[at - PAGE_BESIDE];
#else
            net.buf[13 + i] = page_rest[at];
#endif
        }
        out->sum = net_sum((uint8_t *)net.buf + L4 + 20, out->len, 0);
        return;
    }
    static const char head[] = "HTTP/1.1 000 \r\nContent-Type: application/json\r\nConnection: close\r\nCache-Control: no-store\r\nContent-Length: 000\r\n\r\n";
    uint8_t *b = (uint8_t *)net.buf + L4 + 20, *d = b;
    if (!part) { memcpy(b, head, sizeof head - 1); d += sizeof head - 1; }
    unsigned len = 0;
    out->last = 1;
    if (w_code == 200) {
        if (what == R_EVENTS) { events_record(d, ms); d += len = EVENTS_LEN; }
        else {
            int more = what == R_DETAILS;
            len = more ? WEB_DETAILS_LEN : WEB_STATE_LEN;
            d += web_state(more ? WEB_STATE_PARTS + part : part, d, ms);
            out->last = part == (more ? WEB_DETAILS_PARTS : WEB_STATE_PARTS) - 1;
        }
    }
    if (!part) { web_number(b + 9, w_code, 3); web_number(b + sizeof head - 8, (int)len, 3); }
    out->data = net.buf + 13; out->len = (unsigned)(d - b);
    out->sum = net_sum(b, out->len, 0);
}
