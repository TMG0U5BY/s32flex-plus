/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* When a received stream may be heard. See settle.h. No access to the hardware: tested by tests/host/settletest.c. */
#include "settle.h"

#ifndef SETTLE_MS                        /* shorter in the full-system simulation, like the next one */
#define SETTLE_MS 3000
#endif
#ifndef STOP_MS                          /* longer than the changes that LV1 makes in a patch while it plays */
#define STOP_MS 500
#endif
#define SETTLE_MAX_MS 10000
/* The gaps are counted when an output plays again within 255 samples. A longer one shows by the packets: the longest have 32
 * samples, so one comes every 0.7 ms or sooner. */
#define HOLE_MS 5

static struct settle_in se;              /* the counts of the last turn */
static uint8_t se_open, se_runs;         /* it may be heard; packets come */
static uint32_t se_last, se_clean, se_first;       /* ms: last packet, last fault, first packet of this wait */

void settle_again(void) { se_open = 0; se_runs = 0; }

int settle_step(const struct settle_in *in, uint32_t ms)
{
    int came = in->packets != se.packets;
    int fault = in->damaged != se.damaged || in->gaps != se.gaps || !in->locked;
    se = *in;
    if (came) {
        if (!se_runs) { se_runs = 1; se_first = ms; fault = 1; }
        se_last = ms;
    } else if (se_runs) {                /* judged here only: a turn of the loop can take 9 ms, with packets all along */
        if (ms - se_last > HOLE_MS) fault = 1;
        if (ms - se_last >= STOP_MS) settle_again();
    }
    if (fault) se_clean = ms;
    if (se_runs && (ms - se_clean >= SETTLE_MS || ms - se_first >= SETTLE_MAX_MS)) se_open = 1;
    return se_open;
}
