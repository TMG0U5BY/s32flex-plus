/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* fw/follow.c on a simulated network: two crystals that differ and wander, a sample clock with the steps of the real one
 * (62.5 ns time stamps), messages that wait behind others, get lost, or come from another leader. The true error is known
 * here, and compared with the limits of docs/PLAN.md, step 1.
 * Not simulated: the asymmetry of a network path, which no follower can see, and the jitter of the audio PLL. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "device.h"
#include "follow.h"

device_t dev;                            /* only its rate is used */
#define HZ (dev.rate->hz)

typedef struct {
    const char *name;
    int    seconds;
    double ours, theirs;                 /* ppm */
    double wander;                       /* ppm, sine of 10 minutes on our crystal */
    double warm;                         /* ppm of drift over the first 10 minutes */
    double late, very_late;              /* share of messages behind an audio packet (21 us) or a long frame (123 us) */
    double lost;
    int    change_at, silent;            /* s: another leader takes over after `silent` s without any */
    double change_ppm, change_time;      /* its crystal, and the jump of its time in seconds */
    int    cut_at, cut;                  /* s: cable out */
    int    rival;                        /* a second leader talks all the time */
    double max_us;                       /* allowed after the lock, outside the events */
    int    keeps_lock;                   /* must stay locked through the event */
} scene_t;

static const scene_t scenes[] = {
    { "quiet, 1 h",            3600,  20, -10, 0.2, 0, .13, .01, 0,    0, 0, 0, 0,      0, 0, 0, 5, 0 },
    { "crystals 100 ppm off",  1200, -50,  50, 0.2, 0, .13, .01, 0,    0, 0, 0, 0,      0, 0, 0, 5, 0 },
    { "warming up, 5 ppm",     1800,  30,   0, 0.2, 5, .13, .01, 0,    0, 0, 0, 0,      0, 0, 0, 5, 0 },
    { "busy network",          1800,  20, -10, 0.2, 0, .50, .10, 0,    0, 0, 0, 0,      0, 0, 0, 5, 0 },
    { "one message in 5 lost", 1800,  20, -10, 0.2, 0, .13, .01, .2,   0, 0, 0, 0,      0, 0, 0, 5, 0 },
    { "new leader, same time", 1200,  20, -10, 0.2, 0, .13, .01, 0,  300, 2, 30, 0,     0, 0, 0, 5, 1 },
    { "new leader, new time",  1200,  20, -10, 0.2, 0, .13, .01, 0,  300, 2, 5, -7654.321, 0, 0, 0, 5, 0 },
    { "cable out for 5 min",   1200,  20, -10, 0.2, 0, .13, .01, 0,    0, 0, 0, 0,    300, 300, 0, 5, 0 },
    { "two leaders at once",   1200,  20, -10, 0.2, 0, .13, .01, 0,    0, 0, 0, 0,      0, 0, 1, 5, 0 },
    /* The loop follows a step of the speed of 60 ppm within the 167 us that keep the lock; 100 ppm, the most that two crystals
     * differ, cost the lock for the 40 s of a new search. */
    { "new leader, 60 ppm off", 1200, 20, -30, 0.2, 0, .13, .01, 0,  300, 2, 30, 0,     0, 0, 0, 5, 1 },
    { "new leader, 100 ppm off", 1200, 20, -50, 0.2, 0, .13, .01, 0, 300, 2, 50, 0,     0, 0, 0, 5, 0 },
};

static double rnd(void) { return rand() / (RAND_MAX + 1.0); }

/* Delay of one message in seconds: 3 us of path, plus waiting. */
static double delay(const scene_t *s)
{
    double r = rnd(), d = 3e-6 + rnd() * 2e-7;
    if (r < s->very_late) d += rnd() * 123e-6;
    else if (r < s->very_late + s->late) d += rnd() * 21e-6;
    return d;
}

static void stamp(ptp1_msg_t *m, double t) { double s = floor(t); m->sec = (uint32_t)s; m->ns = (uint32_t)((t - s) * 1e9); }

static int run(const scene_t *s, int seed)
{
    const double dt = 1e-3;
    follow_t f;
    /* sample positions as whole + rest, so that a double keeps its precision */
    double local = 4294967296.0 - HZ * 60. + 0.3;      /* our counter wraps after a minute */
    double leader = 500000.25, theirs = s->theirs, next = 0.1;
    double worst = 0, event = 0, lock_at = -1, spd_t = 0, spd_e = 0, spd = 0;
    uint16_t seq = 65500;
    int lost_lock = 0, id = 1, changed = 0;
    srand(seed);
    follow_reset(&f);
    for (long k = 0; k < s->seconds * 1000l; k++) {
        double t = k * dt;
        double ppm = s->ours + s->wander * sin(t * 2 * M_PI / 600) + s->warm * (t < 600 ? t / 600 : 1);
        double rate = (HZ + f.trim / 16384.0) * (1 + ppm * 1e-6), lrate = 1 + theirs * 1e-6;
        int cut = s->cut_at && t >= s->cut_at && t < s->cut_at + s->cut;
        int gone = s->change_at && t >= s->change_at && t < s->change_at + s->silent;
        uint32_t ms = (uint32_t)(t * 1000 * (1 + ppm * 1e-6)) + 4294900000u;      /* wraps too */
        /* local position `x` seconds from now, with the steps of 62.5 ns */
#define LOCAL(x) ((uint64_t)(floor((local + (x) * rate) / rate * 16e6) / 16e6 * rate * 65536) & 0xffffffffffffull)
        if (s->change_at && !changed && t >= s->change_at + s->silent) {
            changed = 1; theirs = s->change_ppm; leader += s->change_time; id = 2;
        }
        if (follow_tick(&f, ms) && !cut) {
            ptp1_msg_t m = { .kind = PTP1_DELAY_RESP, .seq = f.req_seq, .source = { id } };
            double d = delay(s);
            follow_sent(&f, LOCAL(0));
            stamp(&m, leader + d * lrate);
            if (!gone && rnd() >= s->lost) follow_msg(&f, &m, 0, ms);
        }
        if (t >= next) {
            ptp1_msg_t m = { .kind = PTP1_SYNC, .seq = ++seq, .two_step = 1, .source = { id } };
            double d = delay(s);
            next += 0.25;
            if (!cut && !gone) {
                stamp(&m, leader - 50e-6);
                if (rnd() >= s->lost) follow_msg(&f, &m, LOCAL(d), ms);
                if (s->rival) {
                    ptp1_msg_t r = { .kind = PTP1_SYNC, .seq = seq, .source = { 9 } };
                    stamp(&r, leader + 100);
                    follow_msg(&f, &r, LOCAL(d), ms);
                }
                m.kind = PTP1_FOLLOW_UP;
                stamp(&m, leader);
                if (rnd() >= s->lost) follow_msg(&f, &m, 0, ms);
            }
        }
        /* true error in samples, modulo 2^32 */
        double e = remainder(leader * HZ - local - f.off, 4294967296.0);
        int in_event = (s->change_at && t >= s->change_at && t < s->change_at + 90) ||
                       (s->cut_at && t >= s->cut_at && t < s->cut_at + s->cut + 60);
        if (f.locked && lock_at < 0) lock_at = t;
        if (lock_at >= 0 && in_event) {
            if (!f.locked) lost_lock = 1;
            /* before the first Sync of a new leader nobody can know that the time has changed */
            else if (fabs(e) > event && !(changed && t < s->change_at + s->silent + 0.5)) event = fabs(e);
        }
        if (lock_at >= 0 && t > lock_at + 30 && !in_event) {
            if (!f.locked) lost_lock = 2;
            if (fabs(e) > worst) worst = fabs(e);
            if (t - spd_t >= 10) {                       /* speed over 10 s, in ppm */
                if (spd_t > 0 && t - spd_t < 10.01 && fabs(e - spd_e) / (HZ * 1e-5) > spd) spd = fabs(e - spd_e) / (HZ * 1e-5);
                spd_t = t; spd_e = e;
            }
        } else spd_t = 0;
        local += rate * dt;
        leader += lrate * dt;
        if (local >= 4294967296.0) local -= 4294967296.0;
    }
    double us = 1e6 / HZ;
    int ok = lock_at >= 0 && lock_at < 60 && worst * us < s->max_us && spd < 1 && lost_lock != 2 &&
             !(s->keeps_lock && lost_lock) && event * us < 250;
    printf("%-4s %u Hz, %-24s seed %d: locked after %4.1f s, worst %5.2f us, speed within %.2f ppm", ok ? "ok" : "FAIL",
           HZ, s->name, seed, lock_at, worst * us, spd);
    if (s->change_at || s->cut_at)
        printf(", in the event %.1f us while locked, %s", event * us, lost_lock ? "lock lost and found again" : "lock kept");
    puts("");
    return ok;
}

/* Arguments: number of random seeds per scene, number of one scene, sample rate. */
int main(int argc, char **argv)
{
    int bad = 0, seeds = argc > 1 ? atoi(argv[1]) : 3;
    dev.rate = rate_find(argc > 3 ? (unsigned)atoi(argv[3]) : 48000);
    if (!dev.rate) return 2;
    unsigned first = argc > 2 ? atoi(argv[2]) : 0, end = argc > 2 ? first + 1 : sizeof scenes / sizeof *scenes;
    if (end > sizeof scenes / sizeof *scenes) return 2;
    for (unsigned i = first; i < end; i++)
        for (int seed = 1; seed <= seeds; seed++) bad += !run(&scenes[i], seed);
    printf("follow: %d failed\n", bad);
    return bad != 0;
}
