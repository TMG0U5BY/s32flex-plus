/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* The sample rates. See rate.h. */
#include "rate.h"
#include "device.h"

const rate_t rates[RATES] = {
    { 44100, 3103261618u, 1486077098u, 46242, 235, 0, "44100" },
    { 48000, 3377699721u, 1365333333u, 50332, 256, 0, "48000" },
    { 88200, 3103261618u, 1486077098u, 92484, 470, 1, "88200" },
    { 96000, 3377699721u, 1365333333u, 100663, 512, 1, "96000" }
};

const rate_t *rate_find(uint32_t hz)
{
    for (unsigned i = 0; i < RATES; i++) if (rates[i].hz == hz) return &rates[i];
    return 0;
}

uint64_t rate_pos(uint32_t ns) { return (uint64_t)ns * dev.rate->to_pos >> (30 - dev.rate->dbl); }
uint32_t rate_samples(uint32_t ns) { return (uint32_t)((rate_pos(ns) + 65535) >> 16); }
uint32_t rate_ns(uint64_t pos) { return (uint32_t)(pos * dev.rate->to_ns >> 32 >> dev.rate->dbl); }

int32_t rate_diff(int32_t pos)
{
    uint32_t ns = rate_ns(pos < 0 ? 0u - (uint32_t)pos : (uint32_t)pos);
    return (int32_t)(pos < 0 ? 0u - ns : ns);
}

/* Eight bits are enough for a limit. */
int32_t rate_scaled(int32_t v) { return (int32_t)((int64_t)v * dev.rate->scale >> 8); }
