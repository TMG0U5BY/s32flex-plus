/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő
 * Partly a port of WavesProtocol, Copyright (c) 2026 shaneyake, MIT licence: THIRD_PARTY_NOTICES.md */
/* SoundGrid control plane: discovery, claim, attachment, clock, routing.
 *
 * Port to C of the reference implementation fake_d.py of the WavesProtocol project (MIT licence, see
 * third_party/WavesProtocol); the specification followed is FPGA_control_spec.md of the same project. This module has
 * no I/O: the platform gives it the received frames and the time, and provides the functions at the end.
 *
 * Two times are used:
 *  - `st`, the local sample counter (hardware), which advances at the current rate;
 *  - `ms`, milliseconds, for the paces (beacons, synchronisation exchanges).
 */
#ifndef SG_H
#define SG_H
#include "servo.h"
#include "identity.h"
#include <stdint.h>

#define SG_MAXFRAME   1514          /* Ethernet frame without the FCS: what we send can be longer than what we receive */
#define SG_MAXREPLY   1400          /* longest control frame that we send: 48 streams in a get_rx_status, 36 + 12 + 48 x 28 bytes.
                                     * The tables of streams give back less than the set_config that they come from */
#define SG_MAXCFG     980           /* body of the largest set_config that can arrive: FRAME_MAX in hal.h - 14 - 22 */
#ifdef SG_ONE_IDENTITY              /* see sg_id() */
#define SG_NPROPS     1
#else
#define SG_NPROPS     5             /* only the test identity stores properties */
#endif
#define SG_PROPLEN    32
#define SG_NSEEN      36            /* request types already noted on the console */

/* Limits of the audio block (rtl/audio/audio.v): streams sent and received, channels per transmitted stream. Packet
 * size: 8, 16 or 32 samples, per stream. A stream beyond the limits is not programmed; with hw_limits (identity.h),
 * its result in the reply to set_config is SG_STREAM_REFUSED and stream.get_caps announces these limits. */
#define SG_HW_TX      4             /* transmit slots of the audio block */
/* Announced to LV1: all 4 streams each way. LV1 puts 12 inputs in streams of 10 + 2 channels and, when we
 * are clock master, asks for one more without audio per other receiver (measured 2026-12-23: with a limit of
 * 2, inputs 11 and 12 were silently missing). 16 inputs to a server plus the clock of a computer need 3. */
#ifndef SG_MAX_TX
#define SG_MAX_TX     4
#endif
#ifndef SG_MAX_RX
#define SG_MAX_RX     4
#endif
#if SG_MAX_TX < 1 || SG_MAX_TX > SG_HW_TX || SG_MAX_RX < 1 || SG_MAX_RX > 4
#error "SG_MAX_TX is 1 to SG_HW_TX, SG_MAX_RX 1 to 4"
#endif
#define SG_MAX_CH     16            /* and the packet must fit in SG_MAXFRAME, see tx_take */
#define SG_STREAM_REFUSED 0x27      /* code chosen by us: how LV1 reacts to it is not known */

/* Operating mode, chosen by the OUT switch at power-up (mode.h). The number is also the count of flashes shown on
 * the LEDs and the digit of the build string, which the reply to firmware.get_version carries. */
enum { SG_NORMAL = 2,                         /* 44.1, 48, 88.2 and 96 kHz */
       SG_SAFE = 3 };                         /* 44.1 and 48 kHz, preamps locked off by the gateware */

struct sg_prop { uint32_t id; uint8_t used, len; uint8_t data[SG_PROPLEN]; };
struct sg_seen { uint8_t used; uint8_t mac[6]; uint32_t t1, ms; };
typedef struct sg {
    const struct sg_identity *id;             /* identity presented (identity.h) */
    uint8_t mac[6];
    /* claim */
    uint8_t has_owner, owner[6];
    uint32_t dev_state;                       /* last device.set_state */
    uint32_t ident_until;                     /* latest end of the identification, in ms */
    uint8_t has_ctrl, has_beacon;             /* for the LEDs: our owner, and the clock master, have been heard at all */
    uint32_t ctrl_ms, beacon_ms;              /* and when last, ms */
    /* clock */
    uint32_t rate;
    uint8_t has_master, master[6], m_class, m_prio;
    uint8_t is_master, has_mref, heard;       /* has_mref: moff is known; heard: a beacon of this master has come */
    uint32_t moff;                            /* master counter = local counter + moff */
    servo_t servo;                            /* slave: control of our rate */
    uint32_t changed_st;                      /* our counter when it took the present rate (stale()) */
    uint8_t has_changed;
    uint8_t sync_left, has_t1, synced, lock_reported;      /* precise exchanges left; one is under way; all done; LV1 told */
    /* Beacons: filtered difference (master - local) (the largest of the last 8) and correction measured by the precise
     * exchanges (moff = filtered difference + bcorr once locked). */
    uint32_t bwin[8], bfilt;
    uint8_t bwi, bwn, blow, has_bcorr;        /* blow: beacons in a row that came too late */
    int32_t bcorr, best_rtt;
    uint32_t sync_t1, sync_next_ms;
    uint32_t trans_state, trans_value;        /* master: transition announced in the beacon (words 10, 11) */
    uint32_t unmute_at;                       /* master: local date of the sound back (state 5) */
    uint8_t has_switch; uint32_t switch_at;   /* due date on the local counter */
    uint32_t next_beacon_ms; uint8_t sticky;  /* master: beacons left with word 5 at 1 */
    struct sg_seen seen[4]; uint8_t seen_i;
    /* routing */
    uint32_t token, activated, running;       /* last set_config; last activate_config; the one that runs now */
    uint8_t has_pending; uint32_t pending_token, pending_at;   /* due date on the local counter */
    uint32_t activation_at;                   /* start date of pending_token, master counter */
    uint8_t has_net; uint32_t net_token;      /* the one that the master runs, from its beacon */
    uint16_t cfg_len; uint8_t cfg[SG_MAXCFG];
    /* properties */
    struct sg_prop props[SG_NPROPS]; uint8_t props_i;
    /* counters for debugging */
    uint32_t n_rx, n_tx, n_unknown, n_refused;
    uint16_t seen_req[SG_NSEEN]; uint8_t seen_n;
    uint8_t mode;                             /* SG_NORMAL or SG_SAFE */
} sg_t;

/* Everything at its start: no owner, no master, 48 kHz. */
void sg_init(sg_t *s, const uint8_t mac[6], const struct sg_identity *id, unsigned mode);
/* The identity in use. The normal image has a single one (fw/Makefile): said to the compiler, it leaves out what
 * only the test identity needs, about 500 bytes of a full program memory. */
#ifdef SG_ONE_IDENTITY
#define sg_id(s) ((void)(s), &sg_id_ionic)
#else
#define sg_id(s) ((s)->id)
#endif
/* 88.2 and 96 kHz: 1, else 0. */
static inline unsigned sg_hi(const sg_t *s) { return s->rate > 50000; }
/* A received Ethernet frame (without the FCS). `st`: local counter when it arrived. */
void sg_handle(sg_t *s, const uint8_t *frame, unsigned len, uint32_t st, uint32_t ms);
/* Periodic work, to be called often. `st`: local counter now. */
void sg_tick(sg_t *s, uint32_t st, uint32_t ms);
/* Identification asked for by a controller, 10 s at most. */
#define SG_IDENT_MS 10000
static inline int sg_identifying(const sg_t *s, uint32_t ms) { return s->dev_state == 1 && (int32_t)(s->ident_until - ms) > 0; }
/* Starts it, or its 10 s again, as LV1 does with device.set_state. */
static inline void sg_identify(sg_t *s, uint32_t ms) { s->dev_state = 1; s->ident_until = ms + SG_IDENT_MS; }
/* Clock state as reported to the controller: 0 without a master, 2 synchronising, 1 locked. */
int sg_clock_state(const sg_t *s);

/* Programs the hardware audio block (rtl/audio/audio.v) from the last set_config received, under the token `token`:
 * transmitted and received streams, token, offset of the master counter. Cuts everything if `token` is not that of
 * this set_config (or is 0) or if the rate is above 50 kHz in SG_SAFE.
 * `test`: mask of the inputs replaced by the test signal. Returns the number of transmitted and received streams
 * programmed {sent << 8 | received}. All the writes go through sg_audio_reg(). */
unsigned sg_audio_program(const sg_t *s, uint32_t token, unsigned test);
/* The configuration that must be running at local sample `st`: starts the pending one when its
 * date has passed (§7.4). Returns its token. */
uint32_t sg_running(sg_t *s, uint32_t st);
/* A configuration switch is pending: token of the configuration that starts, and its date on the
 * local sample counter. The configuration running until then is still in the audio block. */
int sg_switch_pending(const sg_t *s, uint32_t *token, uint32_t *at);
/* Offset to give to the audio block: master counter minus local counter. */
uint32_t sg_audio_offset(const sg_t *s);

/* Preamps: state kept by the control plane from the gain and 48 V commands of the IONIC controller gateway
 * (identity.h), translated into an auxiliary message of type 1 for the original MCU. Gain changes go through
 * sg_gain_tick (sg_gain.h), 48 V is in the next message. */
#define SG_NPRE 16
void sg_preamp_set(unsigned ch, unsigned step, int phantom);   /* step 0..19, 48 V */
void sg_preamp_msg(uint32_t w[15]);                            /* complete message of the state; call it when the last one has been read */
unsigned sg_phantom_waits(void);                               /* inputs whose 48 V the original controller has not read yet */
unsigned sg_phantom(void);                                     /* 48 V asked for, bit 0 channel 1 */
/* 48 V of channel `ch` (0 to 15), for LV1 and the web page alike: the lock, the mute (sg_mute.c) and the message are the same. */
void sg_phantom_set(unsigned ch, int on);
/* What the host itself last sent for channel `ch`: gain in dB, -4 if none yet; 48 V, 1 or 0, -1 if none yet. LV1 never asks for the
 * state and goes on from its own values, so whoever changes one elsewhere must be able to see them. */
int sg_host_gain(unsigned ch);
int sg_host_phantom(unsigned ch);
/* Full scale of output `out` (0 to SG_NXLR - 1): +24 dBu, that of the converters, or +18, half the digital level. */
void sg_out_full(unsigned out, int high);
unsigned sg_out_low(void);                                     /* the outputs at +18, bit 0 output 1 */

/* Provided by the platform. */
void sg_audio_reg(unsigned n, uint32_t v);      /* register n of the audio block */
uint32_t sg_meter(unsigned ch);                 /* 24-bit peak: channels 0 to 15 inputs, 16 to 23 outputs, 24 to 27 digital ones */
void sg_preamp_changed(void);                   /* the state of the preamps has changed: send its message */
int sg_preamp_taken(void);                      /* the original controller has taken the last message */
/* Digital level of an input (0 to 15) or an output (16 to 27), reached by a ramp. 65535 is 18 dB. The inputs stay
 * at 0 dB as long as the preamps are locked: the gateware sees to it. */
#define SG_LEVEL_0DB 8192u
void sg_level(unsigned ch, unsigned level);
uint32_t sg_rx_losses(unsigned slot);           /* received stream `slot`, since the last call: gaps [31:16],
                                                 * packets lost, damaged or late [15:0] (rtl/audio/rx_stat.v) */
unsigned sg_chain_len(void);                    /* bits of the last preamp word of the original controller, 0: none seen */
/* Fine adjustment of the local sample rate, in 1/16384 Hz (0 when we are the master). */
void sg_clock_trim(int32_t trim);
/* Sends an Ethernet frame, given without its check sequence. `word` > 0: the hardware replaces the 32-bit word of that index,
 * when the frame leaves, with the master counter (word 0 of a beacon, t3 of a synchronisation reply). */
void sg_send_at(const uint8_t *frame, unsigned len, unsigned word);
uint32_t sg_now(void);                         /* sample counter at this instant (same base as st) */
/* Changes the sample rate, Hz. Returns after the outputs have faded, up to 4.4 ms (outputs.h). */
void sg_set_rate(uint32_t rate);

#endif
