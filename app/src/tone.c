/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <math.h>

#include "tone.h"

#define TWO_PI 6.28318531f

void tone_fill(float *phase, const struct tone_cfg *cfg, uint32_t rate, int64_t now_ms,
	       int16_t *out, size_t n)
{
	const float step = TWO_PI * (float)cfg->freq_hz / (float)rate;
	/* A tone at or above half the sample rate would alias: silence instead. */
	const bool silent = tone_held(cfg, now_ms) || 2U * cfg->freq_hz >= rate;

	for (size_t i = 0; i < n; i++) {
		out[i] = silent ? 0 : (int16_t)((float)cfg->amplitude * sinf(*phase));
		*phase += step;
		if (*phase > TWO_PI) {
			*phase -= TWO_PI;
		}
	}
}

bool tone_held(const struct tone_cfg *cfg, int64_t now_ms)
{
	return cfg->muted || now_ms < cfg->gap_until_ms;
}
