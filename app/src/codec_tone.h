/*
 * SPDX-License-Identifier: Apache-2.0
 */

/* Run-time control of the test tone, for the console commands. */

#ifndef MT_TEST_MIC_CODEC_TONE_H_
#define MT_TEST_MIC_CODEC_TONE_H_

#include <stdbool.h>
#include <stdint.h>

#include "tone.h"

/* amplitude < 0 keeps the current amplitude. */
void codec_tone_set(uint32_t freq_hz, int32_t amplitude);
void codec_tone_mute(bool muted);
/* Silence for ms from now. */
void codec_tone_gap(uint32_t ms);
void codec_tone_get(struct tone_cfg *out);
/* Sample rate of the running stream, 0 before the first one. */
uint32_t codec_tone_rate(void);

#endif /* MT_TEST_MIC_CODEC_TONE_H_ */
