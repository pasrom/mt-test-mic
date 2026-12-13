/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdlib.h>

#include <zephyr/ztest.h>

#include "tone.h"

ZTEST_SUITE(tone, NULL, NULL, NULL, NULL, NULL);

#define N 16000

static int16_t buf[N];

/* Sign changes per second of signal, half of them per period. */
static uint32_t frequency(const int16_t *x, size_t n, uint32_t rate)
{
	uint32_t changes = 0;

	for (size_t i = 1; i < n; i++) {
		if ((x[i - 1] < 0) != (x[i] < 0)) {
			changes++;
		}
	}

	return (uint32_t)((uint64_t)changes * rate / n / 2U);
}

static int peak(const int16_t *x, size_t n)
{
	int p = 0;

	for (size_t i = 0; i < n; i++) {
		p = MAX(p, abs(x[i]));
	}

	return p;
}

static bool silent(const int16_t *x, size_t n)
{
	return peak(x, n) == 0;
}

ZTEST(tone, test_frequency_and_amplitude)
{
	struct tone_cfg cfg = {.freq_hz = 1000, .amplitude = 8000};
	float phase = 0.0f;

	tone_fill(&phase, &cfg, 16000, 0, buf, N);
	zassert_within(frequency(buf, N, 16000), 1000, 2);
	zassert_within(peak(buf, N), 8000, 2);

	/* tone 440 1000, on a CVSD link (8 kHz). */
	cfg.freq_hz = 440;
	cfg.amplitude = 1000;
	tone_fill(&phase, &cfg, 8000, 0, buf, 8000);
	zassert_within(frequency(buf, 8000, 8000), 440, 2);
	zassert_within(peak(buf, 8000), 1000, 2);
}

ZTEST(tone, test_mute)
{
	struct tone_cfg cfg = {.freq_hz = 1000, .amplitude = 8000, .muted = true};
	float phase = 0.0f;

	tone_fill(&phase, &cfg, 16000, 0, buf, 160);
	zassert_true(silent(buf, 160));

	cfg.muted = false;
	tone_fill(&phase, &cfg, 16000, 0, buf, 160);
	zassert_within(peak(buf, 160), 8000, 2);
}

ZTEST(tone, test_silent_above_half_the_rate)
{
	struct tone_cfg cfg = {.freq_hz = 4000, .amplitude = 8000};
	/* Not 0: at 4000 Hz and phase 0 every sample is a zero crossing. */
	float phase = 1.0f;

	tone_fill(&phase, &cfg, 8000, 0, buf, 8000);
	zassert_true(silent(buf, 8000));

	cfg.freq_hz = 3999;
	tone_fill(&phase, &cfg, 8000, 0, buf, 8000);
	zassert_false(silent(buf, 8000));

	cfg.freq_hz = 7000;
	tone_fill(&phase, &cfg, 16000, 0, buf, 8000);
	zassert_within(frequency(buf, 8000, 16000), 7000, 2);
}

ZTEST(tone, test_gap)
{
	struct tone_cfg cfg = {.freq_hz = 1000, .amplitude = 8000, .gap_until_ms = 500};
	float phase = 0.0f;

	tone_fill(&phase, &cfg, 16000, 0, buf, 160);
	zassert_true(silent(buf, 160));
	tone_fill(&phase, &cfg, 16000, 499, buf, 160);
	zassert_true(silent(buf, 160));
	tone_fill(&phase, &cfg, 16000, 500, buf, 160);
	zassert_within(peak(buf, 160), 8000, 2);
}

ZTEST(tone, test_phase_continues_across_blocks)
{
	static int16_t whole[320];
	struct tone_cfg cfg = {.freq_hz = 1000, .amplitude = 8000};
	float phase = 0.0f;

	tone_fill(&phase, &cfg, 16000, 0, whole, ARRAY_SIZE(whole));
	phase = 0.0f;
	tone_fill(&phase, &cfg, 16000, 0, buf, 160);
	tone_fill(&phase, &cfg, 16000, 0, &buf[160], 160);
	for (size_t i = 0; i < ARRAY_SIZE(whole); i++) {
		zassert_within(buf[i], whole[i], 1, "sample %zu", i);
	}
}

ZTEST(tone, test_phase_stays_in_one_period)
{
	struct tone_cfg cfg = {.freq_hz = 7000, .amplitude = 8000};
	float phase = 0.0f;

	/* Many periods: the phase is kept small, so that float keeps its precision. */
	for (int i = 0; i < 100; i++) {
		tone_fill(&phase, &cfg, 8000, 0, buf, N);
		zassert_true(phase >= 0.0f && phase <= 6.2832f, "phase %f", (double)phase);
	}
}

ZTEST(tone, test_held)
{
	struct tone_cfg cfg = {.freq_hz = 1000U, .amplitude = 8000U};

	zassert_false(tone_held(&cfg, 0));
	cfg.muted = true;
	zassert_true(tone_held(&cfg, 0));
	cfg.muted = false;
	cfg.gap_until_ms = 100;
	zassert_true(tone_held(&cfg, 99));
	zassert_false(tone_held(&cfg, 100));
}
