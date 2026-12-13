/* codec_tone.c - test tone CODEC for boards without an audio codec */

/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>

#include <zephyr/kernel.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/printk.h>

#include <zephyr/bluetooth/hci_types.h>

#include "codec.h"
#include "codec_tone.h"
#include "tone.h"

/* Same block layout as the I2S codec: 16-bit stereo, sized for 16 kHz per transfer interval. */
#define MAX_SAMPLE_FREQ 16000
#define MAX_CHANNELS    2
#define BLOCK_FRAMES    (MAX_SAMPLE_FREQ * CONFIG_AUDIO_TRANSFER_INTERVAL / 1000)

static int16_t mono[BLOCK_FRAMES];
static int16_t block[BLOCK_FRAMES * MAX_CHANNELS];
static codec_rx_cb_t codec_rx_cb;
static uint32_t sample_rate;
static float phase;
static uint32_t blocks;

/* Changed by the console commands, read by the tone work. */
static struct k_spinlock cfg_lock;
static struct tone_cfg cfg = {
	.freq_hz = CONFIG_APP_CODEC_TONE_FREQ,
	.amplitude = CONFIG_APP_CODEC_TONE_AMPLITUDE,
};

void codec_tone_set(uint32_t freq_hz, int32_t amplitude)
{
	K_SPINLOCK(&cfg_lock) {
		cfg.freq_hz = freq_hz;
		if (amplitude >= 0) {
			cfg.amplitude = (uint16_t)amplitude;
		}
	}
}

void codec_tone_mute(bool muted)
{
	K_SPINLOCK(&cfg_lock) {
		cfg.muted = muted;
	}
}

void codec_tone_gap(uint32_t ms)
{
	K_SPINLOCK(&cfg_lock) {
		cfg.gap_until_ms = k_uptime_get() + ms;
	}
}

void codec_tone_get(struct tone_cfg *out)
{
	K_SPINLOCK(&cfg_lock) {
		*out = cfg;
	}
}

static void tone_work_handler(struct k_work *work)
{
	codec_rx_cb_t cb = codec_rx_cb;
	struct tone_cfg now_cfg;

	ARG_UNUSED(work);

	codec_tone_get(&now_cfg);
	tone_fill(&phase, &now_cfg, sample_rate, k_uptime_get(), mono, BLOCK_FRAMES);

	for (size_t i = 0; i < BLOCK_FRAMES; i++) {
		block[2 * i] = mono[i];
		block[2 * i + 1] = mono[i];
	}

	if (cb != NULL) {
		cb((const uint8_t *)block, sizeof(block));
	}

	if ((blocks++ % 500U) == 0U) {
		printk("tone: %u blocks of %u frames at %u Hz\n", blocks, BLOCK_FRAMES, sample_rate);
	}
}

static K_WORK_DEFINE(tone_work, tone_work_handler);

static void tone_timer_handler(struct k_timer *timer)
{
	ARG_UNUSED(timer);
	k_work_submit(&tone_work);
}

static K_TIMER_DEFINE(tone_timer, tone_timer_handler, NULL);

int codec_init(uint8_t air_mode)
{
	if (air_mode == BT_HCI_CODING_FORMAT_CVSD) {
		sample_rate = 8000U;
	} else if (air_mode == BT_HCI_CODING_FORMAT_TRANSPARENT) {
		/* Transparent links carry mSBC here, which is 16 kHz. */
		sample_rate = 16000U;
	} else {
		return -EINVAL;
	}

	phase = 0.0f;
	blocks = 0U;
	return 0;
}

uint32_t codec_tone_rate(void)
{
	return sample_rate;
}

int codec_rx_start(codec_rx_cb_t cb)
{
	/* One block holds BLOCK_FRAMES frames, so emit it every BLOCK_FRAMES / rate seconds. */
	k_timeout_t period = K_USEC(BLOCK_FRAMES * USEC_PER_SEC / sample_rate);

	codec_rx_cb = cb;
	k_timer_start(&tone_timer, period, period);
	return 0;
}

int codec_rx_stop(void)
{
	k_timer_stop(&tone_timer);
	codec_rx_cb = NULL;
	return 0;
}

int codec_tx(const uint8_t *data, uint32_t len)
{
	/* Downlink audio is discarded. */
	ARG_UNUSED(data);
	ARG_UNUSED(len);
	return 0;
}

int codec_deinit(void)
{
	return codec_rx_stop();
}
