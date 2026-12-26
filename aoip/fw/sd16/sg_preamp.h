/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő */
/* Answers of the IONIC 16 gateways, for the control plane (sg.c). The preamp functions that the platform and
 * the tests use are in sg.h. */
#ifndef SG_PREAMP_H
#define SG_PREAMP_H
#include "sg.h"

/* Fills the METER_LEN bytes of the meters gateway at `d`; outputs start at index `first_out`. */
void sg_meters(const sg_t *s, uint8_t *d, unsigned first_out);
/* Answers in place a controller frame of IONIC_FRAME bytes, and applies its gain, 48 V or output levels. */
void sg_tunnel_ionic(const sg_t *s, uint8_t *d);

#endif
