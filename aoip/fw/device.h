/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* What this unit is on the audio network, in one place: discovery, the answers to a controller, the flows and the web page
 * must all say the same, or a controller lists the unit and drops it again.
 *
 * Fixed: 32 inputs that are sent, 16 outputs that receive, 24 bit. What a controller can set begins with its default after every start:
 * the settings are lost with the power, there is no safe place for them (docs/interfaces.md). Maker, model and versions: version.h. */
#ifndef DEVICE_H
#define DEVICE_H
#include "rate.h"
#include <stdint.h>

/* S32 counts: 32 inputs (AD_DATA0..3) and 16 analogue outputs (DA_DATA0..1). */
#define TX_CHANNELS   32                 /* our inputs, sent to others */
#define RX_CHANNELS   16                 /* our outputs, fed by others: 16 analogue */
#define SAMPLE_RATE   48000u             /* of the gateware after its configuration; the one in use: dev.rate */
#define SAMPLE_BITS   24
#define NAME_MAX_LEN  32                 /* longest name of a unit or channel, its final zero included */

#define LATENCY_START    1000000u        /* latency of our outputs after a start, ns: the usual one of such units */
/* The longest at 88.2 and 96 kHz, ns: they remember 256 samples, 2.7 ms at 96 kHz. At the lower
 * rates it is 5 ms. */
#define LATENCY_MOST_DBL 2000000u

/* UDP ports. */
enum {
    PORT_PTP_EVENT = 319, PORT_PTP_GENERAL = 320,
    PORT_MEDIA_GROUP = 4321,             /* audio to a multicast group */
    PORT_ARC = 4440, PORT_FLOW = 4455,   /* requests about channels; requests for flows from us */
    PORT_MDNS = 5353,
    PORT_INFO = 8700, PORT_INFO_GROUP = 8702, PORT_HEARTBEAT = 8708, PORT_CMC = 8800,
    PORT_RX_MEDIA = 14336,               /* audio to us: + number of the receive flow. Never reaches the processor */
    PORT_RX_CONTROL = 14592,             /* our own requests for flows leave from here, their answers come back here */
    PORT_TX_MEDIA = 14848                /* our audio leaves from here: + number of the transmit flow; the receiver's signs of
                                            life come back to it */
};

/* An IPv4 address as it lies in a frame, read as a little-endian word. Addresses are only copied and compared. */
#define IPV4(a, b, c, d) ((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | (uint32_t)(d) << 24)
#define GROUP_PTP        IPV4(224, 0, 1, 129)
#define GROUP_MDNS       IPV4(224, 0, 0, 251)
#define GROUP_INFO       IPV4(224, 0, 0, 231)
#define GROUP_HEARTBEAT  IPV4(224, 0, 0, 233)

/* The OUT switch at power-up (mode_pos() of mode.h) chooses the defaults of address and sample rate, and nothing else. What a controller sets
 * wins until power-off; "clear" and the factory settings go back to them.
 *   1-8    address found by itself, 48 kHz
 *   9-16   address found by itself, 96 kHz
 *   17-24  the fixed address of address.c, 96 kHz */
enum { OUT_1_8, OUT_9_16, OUT_17_24 };

typedef struct device {
    uint8_t  mac[6];
    uint8_t  id[8];                      /* the address as EUI-64: FF FE in its middle */
    char     name[NAME_MAX_LEN];         /* also the host name; set by names.c. The default: "S32-" and the last three bytes of
                                            the address in hexadecimal */
    const rate_t *rate;                  /* the sample rate in use. Changed by clock_rate() alone, which main.c calls */
    const rate_t *next_rate;             /* the one asked for, until main.c has changed to it; may be the same; 0: none */
    uint8_t  position;                   /* of the OUT switch at power-up. Turned later it changes nothing */
    uint8_t  preferred;                  /* we want to lead the clock */
    uint32_t latency_ns;                 /* delay of our outputs chosen in the controller; rx.c plays later if a flow needs it */
    uint32_t identify_until;             /* the LEDs blink until then, ms; 0: no */
} device_t;
extern device_t dev;

/* Fills `dev` from the Ethernet address, with the defaults for `position` of the OUT switch. */
void device_init(const uint8_t mac[6], unsigned position);
/* The sample rate that the OUT switch stands for. */
const rate_t *device_default_rate(void);

/* The unit is called by its default name. */
void device_default_name(void);

/* Default name of channel `ch` (1 to 99), for inputs and outputs alike: two digits and a zero, 3 bytes. */
void channel_name(unsigned ch, char *s);

#endif
