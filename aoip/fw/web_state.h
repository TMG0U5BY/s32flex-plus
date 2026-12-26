/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* What the web page reads, as JSON, in place of ../base/sd16/fw/web_state.h (shadow.h). Three objects; two of them are cut in parts
 * that go out in a segment of their own. Numbers have a fixed width, filled up with spaces, so the length is known before the first
 * part is written: whoever changes the fields changes the lengths here, and the tests compare. 999 bytes are the most that web.c
 * can say.
 *
 * The page is the one of every firmware of the SD16 (../base/web). A field that the sd16 target has too has its name and
 * its meaning: that is what the common part of the page reads. The others are read by fw/web/aoip.txt.
 *
 * The state, for GET /s and after a change:
 *   firmware   version, date and commit of the build, as the page shows them (FW_BUILD of version.h). label  what the page calls this
 *              firmware
 *   locked     1: the preamps are not driven, gain and 48 V have no effect: only until main.c has released them after the start
 *   clock      0 no leader yet, 1 we follow and are locked, 2 we follow and are not yet: muted, 3 we lead.  rate  Hz, the one in use.
 *              preferred  1: a controller has made us the preferred leader.  address  how it was found: 0 our own choice, 1 DHCP, 2 fixed
 *              by a controller, 3 by the OUT switch; 4 more: the switch wants its address, but another unit has it.  identify  1: the
 *              LEDs blink
 *   damaged    audio packets with a wrong check sequence; gaps in the outputs; both modulo 65536, since the last clear
 *   offset     last error of our time, ns. behind  so many samples behind the network the outputs play: the latency of the details, or more if
 *              a sender needs it
 *   state      of outputs 1 to 16, enum rx_state (rx.h)
 *   gain       of inputs 1 to 32, dB (0 dB for 1-16; -3 dB, safe relay step 0, for 17-32 until changed). p48  48 V commanded for
 *              inputs 1 to 32, 0 while locked: the voltage is not measured. ref  of outputs 1 to 16, dBu
 *   in, out    peaks of the 32 inputs and the 16 analog outputs, dBFS (peaks_db(): 0 is a clip, -94 nothing)
 *
 * The details, for GET /d:
 *   name       of the unit on the network
 *   label, version, built, commit   version.h: what this firmware is called, its version, and the commit of git that it was built
 *              from with the date of that commit; a + behind the commit: a file differed from it
 *   mac, ip, mask, router   byte by byte. lease  seconds left, 0: the address is no server's
 *   reserve    least time to spare of a received packet since the last reading, samples; 255: none came. worst  the least since
 *              the last clear
 *   lost       packets that came after their date or are of another time, modulo 65536, since the last clear
 *   leader     its Ethernet address, zeros: none. drift  correction of our sample rate, parts in 10^9. delay  way through the
 *              network, ns. latency  chosen in the controller, ms: `behind` has the one in use. switch  OUT switch at power-up: 0 1-8, 1 9-16,
 *              2 17-24 (device.h says what they mean)
 *   link, speed   of each port: 1 there; bits 4:2 of register 31 of its PHY. port  the port in use: always 0, A
 *   crc        frames with a wrong check sequence, modulo 256
 *   pll        Hz. cell  smallest and largest cell of the converter frame (outputs_seen()). adc  frames misread, modulo 65536
 *   phase      receive phase; phases  changes of it since start-up
 *   tx, rx     audio packets, modulo 65536. control  frames for the processor: received, and lost for want of room in its queue
 *   from       of outputs 1 to 16: channel@unit subscribed to, "": nothing. WEB_FROM_LEN characters at most, a longer one is cut
 *
 * The transmit flows, for GET /e, which is the event log in the sd16 target: both fill the side panel of the page.
 *   to, slots, size   of the 8 flows: address of the receiver or multicast group, 4 numbers each; channels, 0: none; samples per packet */
#ifndef WEB_STATE_H
#define WEB_STATE_H
#include "version.h"
#include <stdint.h>

/* The lengths grow with the texts of version.h; tests/test_web.py compares them with what comes. */
#define WEB_STATE_PARTS    3
#define WEB_STATE_LEN      (638 + sizeof FW_BUILD + sizeof FW_LABEL)
#define WEB_DETAILS_PARTS  5
#define WEB_FROM_LEN       25            /* characters of a source: see web_state.c */
#define WEB_DETAILS_LEN    (951 + sizeof FW_LABEL + sizeof FW_VERSION + sizeof FW_DATE + sizeof FW_COMMIT)
_Static_assert(WEB_DETAILS_LEN <= 999, "web.c says a length in three digits");
#define WEB_FLOWS_PART     (WEB_STATE_PARTS + WEB_DETAILS_PARTS)
#define WEB_FLOWS_LEN      195

/* Writes part `part` at `d`, those of the details behind those of the state, then the flows, and returns its length. */
unsigned web_state(unsigned part, uint8_t *d, uint32_t ms);
/* Writes `n` at `d` in `width` places, 7 at most, with spaces in front. In ../base/sd16/fw/web_number.c. */
void web_number(uint8_t *d, int n, unsigned width);
/* The gateware does not drive the preamps: main.c has not released them. */
int web_locked(void);
/* Gain asked for on input `ch`, in whole dB. */
int web_gain(unsigned ch);
/* The counters start again from here, for every reader of the page. */
void web_clear(void);

/* Provided by main.c: what the hardware says. R_PRE; R_PLL; R_COUNTERS; R_RXCHECK; R_RXPHASE with the changes of the phase since
 * start-up in bits 15:8; outputs_seen(); R_ADCLINK; R_STATUS (hal.h). Clears nothing. */
enum { HW_PRE, HW_PLL, HW_CONTROL, HW_CHECK, HW_PHASE, HW_CELL, HW_ADC, HW_PORTS, WEB_HW };
void web_hw(uint32_t w[WEB_HW]);

#endif
