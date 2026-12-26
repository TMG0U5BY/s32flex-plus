/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Follower of the network clock: see follow.h.
 *
 * Every Sync gives a = error - delay, every answer to a request b = error + delay. A message that waited behind another
 * frame can only lower a and raise b, so the largest a and the smallest b of a window are the ones that did not wait.
 *
 *   SPEED  trim constant, two points 8 s apart: a direct measurement of the speed, repeated until it changes by < 1 ppm
 *   PLACE  whole samples are put right once, by `off`
 *   TRACK  proportional-integral loop, natural frequency 0.2 rad/s, damping 1; `off` does not move any more
 *
 * Speed first: with 50 ppm of difference the windows would hold values that have aged by 5 samples. */
#include "follow.h"
#include "device.h"

enum { SPEED, PLACE, TRACK };

#define SAMPLE      65536
#define KP_NUM      6554                 /* 0.4 Hz per sample = 0.1 trim unit per unit of error */
#define KI_NUM      671                  /* 0.04 Hz per sample-second */
#define SPEED_MS    8000                 /* between the two points */
#define WINDOW_MS   2000                 /* search of each point */
/* Limits at 48 kHz. They stand for times, so they go through rate_scaled(); the gains above do not, they are Hz per sample. */
#define FINE        786                  /* 1 ppm, in trim units */
#define NEAR        (SAMPLE * 6 / 25)    /* 5 us */
#define DROP        (SAMPLE / 10)        /* 2 us */
#define FAR         (8 * SAMPLE)         /* 167 us; AoIP hardware is said to stand 250 us */
#define JUMP        (48 * SAMPLE)        /* 1 ms: no drift, another time */
#define SILENT_MS   1500                 /* the leader is gone, another one may take over */
#define LOST_MS     3000

static int32_t clamp(int32_t x, int32_t max) { return x > max ? max : x < -max ? -max : x; }

/* Position of a time of the leader. */
static uint64_t position(uint32_t sec, uint32_t ns) { return ((uint64_t)(sec * dev.rate->hz) << 16) + rate_pos(ns); }

static void put(follow_win_t *w, unsigned size, int32_t v)
{
    w->v[w->i] = v;
    if (++w->i >= size) w->i = 0;
    if (w->n < size) w->n++;
}

/* Largest value of a window, or smallest with sign = -1. */
static int32_t extreme(const follow_win_t *w, int sign)
{
    int32_t x = w->v[0];
    for (unsigned k = 1; k < w->n; k++) if (sign > 0 ? w->v[k] > x : w->v[k] < x) x = w->v[k];
    return x;
}

static void clear(follow_t *f) { f->a.n = f->a.i = f->b.n = f->b.i = 0; f->has_req = 0; }

static void enter(follow_t *f, unsigned state, uint32_t ms)
{
    f->state = state;
    f->good = f->bad = 0;
    f->begin = ms;
    f->best_ms = 0;
    f->first_ms = 0;
    clear(f);
    if (state != TRACK) f->locked = 0;
}

static void shift(follow_t *f, int64_t e)
{
    f->off += (uint32_t)((e + SAMPLE / 2) >> 16);
    f->steps++;
}

void follow_reset(follow_t *f)
{
    uint8_t *p = (uint8_t *)f;
    for (unsigned i = 0; i < sizeof *f; i++) p[i] = 0;
}

/* Speed: the best point of the first 2 s and the best one of 2 s, 8 s later. best_ms = 0: none yet. */
static void speed(follow_t *f, int32_t a, uint32_t ms)
{
    uint32_t t = ms - f->begin;
    if (t >= WINDOW_MS && !f->first_ms) {
        if (!f->best_ms) { f->begin = ms; t = 0; }
        else { f->first_a = f->best; f->first_ms = f->best_ms; f->best_ms = 0; }
    }
    if (f->first_ms && t < SPEED_MS) return;
    if (f->first_ms && t >= SPEED_MS + WINDOW_MS && f->best_ms) {
        /* 250 ppm over 12 s are 288 samples at 96 kHz: x 100 still fits; the rest of the factor (250) after the division */
        int32_t d = clamp(f->best - f->first_a, rate_scaled(150 * SAMPLE)), fine = rate_scaled(FINE);
        int32_t c = d * 100 / (int32_t)(f->best_ms - f->first_ms) * 5 / 2;
        f->integ = clamp((f->integ >> 10) + c, rate_scaled(FOLLOW_TRIM_MAX)) * 1024;
        f->trim = f->integ >> 10;
        enter(f, c < fine && c > -fine ? PLACE : SPEED, ms);
        return;
    }
    if (!f->best_ms || a > f->best) { f->best = a; f->best_ms = ms ? ms : 1; }
}

/* The leader has another time than ours: the outputs mute at once, but only a leader that insists moves `off`. */
static void jumped(follow_t *f, int64_t a, uint32_t ms)
{
    f->locked = 0;
    f->good = 0;
    if (++f->bad < 4) return;
    shift(f, a);
    enter(f, PLACE, ms);
}

static void track(follow_t *f, uint32_t ms)
{
    uint32_t dt = ms - f->last;
    int32_t e = extreme(&f->a, 1) + f->delay, c, jump = rate_scaled(JUMP), far = rate_scaled(FAR), near = rate_scaled(NEAR);
    int32_t most = rate_scaled(FOLLOW_TRIM_MAX);
    f->last = ms;
    /* A sudden drop is most likely a window in which every Sync waited: a real one is still there 1 s later. */
    if (f->locked && e > -jump && e < f->err - rate_scaled(DROP) && ++f->doubt <= 4) { f->trim = f->integ >> 10; return; }
    f->doubt = 0;
    f->err = e;
    if (e > jump || e < -jump) { jumped(f, 0, ms); return; }
    f->bad = 0;
    if (dt > 1000) dt = 1000;
    c = clamp(e, far);
    f->integ = clamp(f->integ + (int32_t)((int64_t)c * (int32_t)dt * KI_NUM >> 16), most * 1024);
    f->trim = clamp((f->integ >> 10) + (int32_t)((int64_t)c * KP_NUM >> 16), most);
    if (e > far || e < -far) { f->locked = 0; f->good = 0; }
    else if (e > near || e < -near) f->good = 0;
    else if (f->good < FOLLOW_SYNCS) f->good++;
    else f->locked = 1;
}

/* The exact departure of the Sync received at `at`. */
static void departed(follow_t *f, const ptp1_msg_t *m, uint64_t at, uint32_t ms)
{
    int64_t a = (int64_t)((position(m->sec, m->ns) - at - ((uint64_t)f->off << 16)) << 16) >> 16;
    f->sec = m->sec;
    f->sec_pos = m->sec * dev.rate->hz;
    if (a > 1000 * SAMPLE || a < -1000 * SAMPLE) {       /* another time: too far for the windows */
        if (f->state == TRACK) { jumped(f, a, ms); return; }
        shift(f, a);
        enter(f, f->state, ms);
        return;
    }
    if (f->state == SPEED) { speed(f, a, ms); return; }
    put(&f->a, FOLLOW_SYNCS, a);
    if (f->state == TRACK) { track(f, ms); return; }
    if (f->a.n == FOLLOW_SYNCS && f->b.n == FOLLOW_REQS) {
        int32_t hi = extreme(&f->a, 1), lo = extreme(&f->b, -1);
        f->delay = (lo - hi) / 2;
        shift(f, (hi + lo) / 2);
        enter(f, TRACK, ms);
        f->last = ms;
    }
}

void follow_msg(follow_t *f, const ptp1_msg_t *m, uint64_t at, uint32_t ms)
{
    int same = f->has_src;
    for (unsigned i = 0; i < 8; i++) if (f->source[i] != m->source[i]) same = 0;
    if (!same) {
        if (m->kind != PTP1_SYNC || (f->has_src && ms - f->heard < SILENT_MS)) return;
        for (unsigned i = 0; i < 8; i++) f->source[i] = m->source[i];
        /* The new leader followed the old one: its time is the same, so TRACK goes on. If not, track() sees the jump. */
        clear(f);
        if (!f->has_src) enter(f, SPEED, ms);
        f->has_src = 1;
    }
    if (m->kind == PTP1_SYNC) {
        if (ms - f->heard > SILENT_MS) { clear(f); f->last = ms; if (f->state != TRACK) enter(f, f->state, ms); }
        f->heard = ms;
        f->sync_seq = m->seq;
        f->sync_at = at;
        f->has_sync = m->two_step;
        if (!m->two_step) departed(f, m, at, ms);
    } else if (m->kind == PTP1_FOLLOW_UP && f->has_sync && m->seq == f->sync_seq) {
        f->has_sync = 0;
        departed(f, m, f->sync_at, ms);
    } else if (m->kind == PTP1_DELAY_RESP && f->has_req && m->seq == f->req_seq) {
        int64_t b = (int64_t)((position(m->sec, m->ns) - f->req_at - ((uint64_t)f->off << 16)) << 16) >> 16;
        f->has_req = 0;
        if (f->state == SPEED || b > 1000 * SAMPLE || b < -1000 * SAMPLE) return;
        put(&f->b, FOLLOW_REQS, b);
        if (f->state == TRACK && f->b.n == FOLLOW_REQS && f->a.n == FOLLOW_SYNCS) {
            int32_t d = (extreme(&f->b, -1) - extreme(&f->a, 1)) / 2;
            /* late messages only make the path look longer: believe that slowly */
            f->delay += (d - f->delay) / (d > f->delay ? 16 : 4);
        }
    }
}

void follow_alone(follow_t *f)
{
    f->locked = 0; f->good = 0;
    f->trim = f->integ >> 10;
}

void follow_rate(follow_t *f, const rate_t *from, uint32_t ms)
{
    /* In hundreds of Hz: 250 ppm of 96 kHz x 960 still fits. */
    f->trim = (f->integ >> 10) * (int32_t)(dev.rate->hz / 100) / (int32_t)(from->hz / 100);
    f->integ = f->trim * 1024;
    f->err = f->delay = 0;
    f->has_sync = 0;
    enter(f, f->state == SPEED ? SPEED : PLACE, ms);
}

int follow_tick(follow_t *f, uint32_t ms)
{
    if (!f->has_src) return 0;
    if (ms - f->heard > LOST_MS) { follow_alone(f); return 0; }
    if (ms - f->asked < 1000) return 0;
    f->asked = ms;
    f->has_req = 0;
    f->req_seq++;
    return 1;
}

void follow_sent(follow_t *f, uint64_t at) { f->req_at = at; f->has_req = 1; }
