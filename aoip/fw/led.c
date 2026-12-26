/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* LEDs of the ports. See led.h. Each bicolor LED has two bits: 00 green,
 * 01 or 10 red, 11 off. The S32 follows the S32Flex+ SoundGrid indication:
 * port A green when its link is up, red when its link is down; port B green
 * flash for received traffic, red off. */
#include "led.h"
#include "mode.h"

enum { GREEN = 0, FAULT = 1, NO_LINK = 2, OFF = 3 };

unsigned led_reg(const led_in_t *in, uint32_t ms)
{
    unsigned a, b, slow = ms & 1023;
    if (in->mode == MODE_WAIT) a = b = OFF;
    else if (!mode_network(in->mode)) a = b = slow < 512 ? NO_LINK : OFF;   /* fault of the unit: both red, slowly */
    else if (in->identify) a = b = GREEN;                                   /* all four LEDs on in s32_main */
    else {
        a = in->links & 1 ? GREEN : NO_LINK;                               /* port A: green link, red no link */
        b = in->activity ? GREEN : OFF;                                    /* port B: green traffic pulse */
    }
    return (b << 2) | a;
}
