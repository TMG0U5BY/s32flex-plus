/* Copyright (c) 2026 Norman Alié and the OpenStagebox contributors
 * SD16 port: Rieger Gergő */
/* Bodies of the replies to stream.get_rx_table, get_tx_table and get_rx_status, for the control plane (sg.c). Each
 * function writes at `b` the body for the request body `q`, and returns its end. */
#ifndef SG_TABLES_H
#define SG_TABLES_H
#include "sg.h"

/* As many entries as fit before `end`, the end of the frame buffer. */
uint8_t *sg_rx_table(const sg_t *s, uint8_t *b, const uint8_t *end, const uint8_t *q);
uint8_t *sg_tx_table(const sg_t *s, uint8_t *b, const uint8_t *end, const uint8_t *q);
/* `st`: local sample counter now; the token reported changes on the date of a switch. */
uint8_t *sg_rx_status(sg_t *s, uint8_t *b, const uint8_t *q, uint32_t st);

#endif
