/*
 * SPDX-License-Identifier: Apache-2.0
 */

/* Test tone generator: a sine with a frequency and amplitude that can change
 * at run time, muted, or silent until a point in time.
 */

#ifndef MT_TEST_MIC_TONE_H_
#define MT_TEST_MIC_TONE_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct tone_cfg {
	uint32_t freq_hz;
	/* Peak amplitude, 16-bit PCM. */
	uint16_t amplitude;
	bool muted;
	/* Silent while the uptime is below this, in ms. */
	int64_t gap_until_ms;
};

/* Whether the console holds the uplink silent: muted, or within a gap. The
 * tone and the clip both stay silent then.
 */
bool tone_held(const struct tone_cfg *cfg, int64_t now_ms);

/* Fill n mono samples at rate Hz. The phase goes on across calls and also
 * while the output is silent, so the tone resumes without a jump in frequency.
 */
void tone_fill(float *phase, const struct tone_cfg *cfg, uint32_t rate, int64_t now_ms,
	       int16_t *out, size_t n);

#endif /* MT_TEST_MIC_TONE_H_ */
