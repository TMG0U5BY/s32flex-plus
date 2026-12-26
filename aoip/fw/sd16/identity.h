/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő */
/* Identities presented to the SoundGrid controller.
 *
 * The controller chooses the device module from the pair (vendor, device) read in the reply to firmware.get_version
 * (words 2 and 3, repeated in 6 and 7), then reads a property of that model before it adds the device. See
 * docs/protocols/soundgrid/device-identity.md and docs/developer/firmware-architecture.md.
 *
 *  - sg_id_ionic: Waves IONIC 16 (vendor 21, device 0), driven by the module LV1 already has. The only
 *    identity that shows the 16 inputs;
 *  - sg_id_d: DiGiGrid D, values of a real D recorded by WavesProtocol; reference of the tests, test image only
 *    (make fw IDENTITY=D).
 *
 * The normal image contains sg_id_ionic only. The tables stay in ROM (const).
 */
#ifndef IDENTITY_H
#define IDENTITY_H
#include <stdint.h>

enum { TUN_NONE = 0, TUN_IONIC = 1 };

/* Outputs: XLR 1 to 8, then the four channels of the two AES3 pairs on the ULTRANET sockets. */
#define SG_NXLR           8
#define SG_NOUT           12

struct sg_identity {
    char name[12];               /* presence name (name_len characters, without a final zero) */
    uint8_t name_len;
    uint8_t nservices;
    uint16_t services[8];
    /* The reply to firmware.get_version. LV1 compares it with its own package, so the values are those that it expects. */
    uint8_t fw_a[4], fw_b[4];    /* version_a, version_b (shown as 1.b0.b1; b2 must not be 0) */
    uint16_t words[9];           /* identity words; 2 and 3 (repeated in 6 and 7): vendor, device. The meaning of the
                                  * others is not known */
    char build[44];              /* build string, final zero included in the reply; with
                                    hw_limits its last digit is replaced by the operating mode */
    uint8_t pad4;                /* firmware reply padded to a multiple of 4 bytes */
    uint8_t inputs, outputs;     /* channels announced (stream.get_caps) */
    uint8_t dac_out[SG_NOUT];    /* announced output played by each of ours */
    uint8_t prop_id, prop_value; /* property of the model, stored at start-up (0: none) */
    uint8_t prop_default;        /* an unknown property read without data is u32 prop_value */
    uint8_t prop_echo;           /* an unknown block (register access) is returned as it is */
    uint8_t prop_gateway;        /* identifier = gateway, flags = sub-command, nothing stored */
    uint8_t tunnel;              /* TUN_IONIC: 0x45 and 0x46 */
    uint8_t mac_mode;            /* byte 2 of the MAC address in safe mode, one less than in normal mode (0: fixed address, sg_id_d) */
    uint8_t hw_limits;           /* 1: stream.get_caps and the results of set_config state the limits
                                    of the audio block (SG_MAX_TX, SG_MAX_RX, sg.h); 0: values of the D */
};

extern const struct sg_identity sg_id_ionic, sg_id_d;

#define ID_D_MAC          { 0x00, 0x1c, 0xd1, 0xfd, 0x00, 0x01 }

#define METER_LEN         512

/* IONIC 16 gateways, carried by clock.property: the property number is the gateway, the
 * flags field the sub-command.
 * 0x45, sub-command 1: controller. A 68-byte frame of pairs (control, data): 03 command, 02 d0, ... 02 d31,
 * 02 checksum (sum of the odd bytes). The host compares the reply with its request, except for the
 * information commands 4 to 6. 0x46: FPGA. Sub-command 1: protocol version (prop_value); 4: meters, 512
 * bytes, inputs from index 0, outputs after the 18 inputs; 6 and 7: settings, returned unchanged. */
#define IONIC_MICRO_PROP  0x45
#define IONIC_FPGA_PROP   0x46
#define IONIC_METER_SUB   4
#define IONIC_FRAME       68
#define IONIC_CMD_INFO    5            /* d0 to d3 hardware version, d4, d5 firmware version, d6, d7 protocols (FPGA, LV1 module):
                                        * LV1 refuses the device unless both are 1 */
#define IONIC_CMD_LEVEL   3            /* d0 to d11: full scale of line outputs 1 to 12, 1 = +24 dBu, 0 = +18 dBu */
#define IONIC_CMD_TEMP    6            /* d0, d1 tenths of a degree, d2 power supply flags */
#define IONIC_PSU_INT     5            /* d2: first lamp of the panel, INT, green (bit 0 fitted, bit 2 working); bits 1 and 3 are
                                        * the same for the second one, EXT, dark */
#define IONIC_CMD_GAIN    7            /* d0 channel, d1 gain in dB + 3 (line mode: 3), d2 1 = the channel just left line mode */
#define IONIC_CMD_48V     8            /* d0 channel, d1 1 = on */
/* 9: HMX, the harmonic enhancer, 10: impedance of the microphone input; d0 channel, d1 1 or 0. Analog circuits that the
 * SD16 does not have: answered like every other command, without effect. */

/* Class and priority reported as long as there is no clock master, as the reference device does. */
#define ID_OWN_CLASS      1
#define ID_OWN_PRIO       2

#endif
