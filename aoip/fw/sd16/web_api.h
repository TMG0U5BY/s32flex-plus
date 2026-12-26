/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* The requests of the web that change something, for web.c. All is in the first line; a body is not looked at.
 *
 *   PUT /gain/<1-32>/<-3 to 60>         gain in dB; 0 is what LV1 calls line mode
 *   PATCH /gain/<1-32>/up, /down        1 dB more or less. No PUT: a client may repeat that by itself, and a step must not be repeated
 *   PUT /48v/<1-32>/off                 at once, also while the preamps are locked
 *   PUT /48v/<1-32>/on?confirm=yes      never without the confirmation
 *   PUT /out/<1-16>/18, /24             full scale of an output in dBu
 *   PUT /identify                       the LEDs of the ports blink for 10 s
 *   PUT /clear                          web_clear(), web_state.h
 *
 * Gain, 48 V and output go through the functions that the commands of LV1 use (sg_gain.h, sg.h): the last one wins, whoever sent
 * it, and the mute, the order of trims and relays, and the lock are the same. LV1 is not told, there is no way to: web_state.h shows
 * what it last sent.
 *
 * Another web site in a browser of the same network cannot send these: PUT and PATCH make the browser ask first (OPTIONS), and the
 * answer is no. */
#ifndef WEB_API_H
#define WEB_API_H
#include <stdint.h>

#define WEB_LINE 27              /* longest line that is one of these, its last space included */

/* Carries out the request that begins with `line`, a string of WEB_LINE characters at most. Returns the code of the answer: 200 done,
 * 400 a channel or a value that does not exist, 404 no such request, 423 the preamps are locked, 428 the confirmation is missing.
 * Unless it is 200, nothing has changed. */
unsigned web_api(const char *line, uint32_t ms);

#endif
