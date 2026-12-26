/* Copyright (c) 2026 Rieger Gergő and the OpenStagebox contributors */
/* The peaks of the meters for two readers. A read of the audio block clears a peak, and LV1 reads them: whatever the web page
 * takes out must still reach LV1, and the other way round. So each reader leaves for the other what it has read. */
#ifndef PEAKS_H
#define PEAKS_H
#include <stdint.h>

/* Highest peak of channel `ch` (0 to 31 inputs, 32 to 47 outputs) since the last call for the host: 24 bits, exactly what it
 * would read from the audio block alone. */
uint32_t peaks_host(unsigned ch);
#define PEAKS_MS   200                   /* the values for the web are at least that old before new ones are taken */
#define PEAKS_NONE 94                    /* nothing at all */
/* The same for the web, in whole dB below full scale, right within 1.5 dB: 0 is a clip. To be called for all channels, 0 first. All readers
 * within PEAKS_MS get the same values, so that several pages do not take each other's peaks. */
unsigned peaks_db(unsigned ch, uint32_t ms);

/* Reads the peak for both, when neither has for a while. */
void peaks_look(unsigned ch);
/* The channels that were at full scale in a peak read since the last call, bit per channel. */
uint64_t peaks_clipped(void);

/* Provided by the platform: reads the peak out of the audio block, which clears it. */
uint32_t peaks_take(unsigned ch);

#endif
