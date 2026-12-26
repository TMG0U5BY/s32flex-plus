/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő */
/* Patterns of the two-colour LEDs of ports A and B (docs/user/sd16.md has the table for users). The port in use shows the state of
 * the unit, the other one only whether it has a link.
 *
 * The original MCU lights the LEDs from bits 3:0 of register 0x0F, read every 100 ms: for each port, (no link,
 * fault) = 00 steady green, 01 or 10 red blinking at 5 Hz, 11 off. The firmware writes these bits into R_LED; the
 * gateware forces "no link" on port A when the port in use has none (never on B, so that B can light up in green
 * during the identification without a cable on B). The "no link" bit of port A also stops the MCU from reading the
 * gains and the 48 V: with a link on the port in use, the firmware sets it only in error, during the identification and while the
 * mode is shown. So with B in use and nothing on A, the LED of A cannot be off: it blinks red.
 * No I/O: tested on the host.
 */
#ifndef LED_H
#define LED_H
#include "sg.h"
#include <stdint.h>

/* The number in front is the priority, 1 first (led_pattern()); the order of the names is not. */
enum led_pattern {
    LED_ERROR = 1,           /* 1: 3 x (250 ms red, 250 ms off), then 1 s off */
    LED_IDENTIFY,            /* 2: green / off, 250 ms / 250 ms; B in opposite phase to A */
    LED_NO_LINK,             /* 3: port in use, or A, without a link: blinking red (original behaviour) */
    LED_OFF,                 /* 3: B without a link while A is in use: off */
    LED_FAULT,               /* 5: green / red, 500 ms / 500 ms */
    LED_LINKED_IDLE,         /* 6: green, red flash of 250 ms every 2 s; also the port not in use, with a link */
    LED_IN_USE,              /* 7: steady green */
    LED_HEARS_NOTHING,       /* 4: the port in use has a link and hears nothing: red, green flash of 250 ms every 2 s */
};

struct led_port {
    uint8_t link;            /* Ethernet link present */
    uint8_t attached;        /* a controller has attached us and shows up on this port */
    uint8_t in_net;          /* attached, clock locked or master */
    uint8_t conn_err;        /* attached but in error (slave not locked, losses, collision), or a fault of the unit */
    uint8_t deaf;            /* link present, no right frame for 5 s: nothing sent there, or the reception does not work */
};

struct led_in {
    uint8_t error;           /* device in error (DNA, silent MCU) */
    uint8_t identify;        /* identification asked for by LV1 */
    uint8_t used;            /* port in use: 0 A, 1 B */
    uint8_t other_link;      /* the other one has a link */
    struct led_port port;    /* state of the port in use */
};

/* What the platform reads for led_state() at each update. */
struct led_src {
    int mode;                /* enum mode (mode.h) */
    uint32_t links;          /* R_STATUS (hal.h): the LINK_ bits */
    uint32_t lost;           /* counter: frames lost by the receive queue */
    uint32_t audio_errors;   /* counter: damaged audio packets and gaps in the outputs */
    uint32_t tdm;            /* counter: frames of the converters */
    uint32_t good;           /* counter: frames received on the port in use with a right CRC, for any address */
    uint32_t pre;            /* R_PRE (hal.h) */
};
/* State of the ports from the control plane and these registers. Call every 50 ms: it remembers when something last
 * moved, and notes the clock of the converters on the console. */
void led_state(struct led_in *in, const sg_t *s, const struct led_src *r, uint32_t ms);
/* Looks at a received frame: a source address equal to ours, `mac`, means another device with the same one, or a loop.
 * Shown for 10 s by led_state(). */
void led_collision(const uint8_t *frame, unsigned len, const uint8_t mac[6], uint32_t ms);

/* Pattern of a port (0 = A, 1 = B), in order of priority. */
int led_pattern(const struct led_in *in, int port);
/* Code (no link << 1 | fault) of a pattern at time `ms`. */
unsigned led_code(int pattern, int link, uint32_t ms);
/* Value of R_LED: bit 3 B without a link, 2 A without a link, 1 B faulty, 0 A faulty. */
unsigned led_reg(const struct led_in *in, uint32_t ms);
/* Value of R_LED while the operating mode is shown at start-up: `n` flashes of the LEDs of both ports, one every
 * MODE_FLASH_MS, then a pause of one flash at least. `t`: milliseconds since the mode is known; over after
 * 4 * MODE_FLASH_MS. The flash is green, or red on port A without a link (forced by the gateware). */
#ifndef MODE_FLASH_MS
#define MODE_FLASH_MS 1000
#endif
unsigned led_mode(unsigned n, uint32_t t);
/* Name of a pattern, for the console. */
const char *led_name(int pattern);

#endif
