/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* Identity and names. See device.h. */
#include "device.h"
#include "util.h"

device_t dev;

void device_default_name(void)
{
    memset(dev.name, 0, sizeof dev.name);
    memcpy(dev.name, "S32-", 4);
    for (unsigned i = 0; i < 6; i++) {
        unsigned v = dev.mac[3 + i / 2] >> (i & 1 ? 0 : 4) & 15;
        dev.name[4 + i] = (char)(v < 10 ? '0' + v : 'a' + v - 10);
    }
}

const rate_t *device_default_rate(void) { return &rates[dev.position == OUT_1_8 ? RATE_48 : RATE_96]; }

void device_init(const uint8_t mac[6], unsigned position)
{
    memset(&dev, 0, sizeof dev);
    memcpy(dev.mac, mac, 6);
    memcpy(dev.id, mac, 3); dev.id[3] = 0xff; dev.id[4] = 0xfe; memcpy(dev.id + 5, mac + 3, 3);
    device_default_name();
    dev.position = (uint8_t)position;
    dev.rate = device_default_rate();
    dev.latency_ns = LATENCY_START;
}

void channel_name(unsigned ch, char *s)
{
    s[0] = '0'; s[2] = 0;
    for (; ch >= 10; ch -= 10) s[0]++;
    s[1] = (char)('0' + ch);
}
