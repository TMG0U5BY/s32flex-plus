/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Leader of the network clock: a Sync every 250 ms, a Follow_Up with the instant when it left, an answer to every Delay_Req.
 * The time that we give is `clk` (clock.h): our sample counter plus `off`, the same count that numbers the audio, never steered
 * while we lead. When to lead is decided in clock.c. */
#ifndef LEAD_H
#define LEAD_H
#include "ptp1.h"
#include "udp.h"

/* Our network time at the local position `pos`, as seconds and ns; also while we follow. */
void lead_time(uint64_t pos, uint32_t *sec, uint32_t *ns);
/* Begins to lead with the time in `clk`; the first Sync goes with the next lead_tick(). */
void lead_start(uint32_t ms);
/* The next message, if one is due; `st`: sample counter now. Returns what clock_tick() returns. */
int lead_tick(uint32_t ms, uint32_t st);
/* Our Sync left at the local position `pos`. */
void lead_departed(uint64_t pos);
/* A Delay_Req that came at the local position `pos` is answered. Returns 1: it has sent. */
int lead_answer(const ptp1_msg_t *req, uint64_t pos);

#endif
