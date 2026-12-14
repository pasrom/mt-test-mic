/* voice.h - VOICE implementation for Bluetooth Hands-Free Profile */

/*
 * SPDX-FileCopyrightText: Copyright 2025-2026 NXP
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Modified from the Zephyr hands-free sample (samples/bluetooth/classic/handsfree):
 * voice_tx_stats() and voice_init_failed_step() added.
 */

#ifndef ZEPHYR_SAMPLES_CLASSIC_HANDSFREE_VOICE_H_
#define ZEPHYR_SAMPLES_CLASSIC_HANDSFREE_VOICE_H_

#include <stdint.h>

typedef void (*voice_rx_cb_t)(const uint8_t *data, uint32_t len);

int voice_init(struct bt_conn *sco_conn, uint8_t air_mode, uint8_t codec_id);
int voice_deinit(void);
int voice_tx(const uint8_t *data, uint32_t len);
int voice_rx_start(voice_rx_cb_t cb);
int voice_rx_stop(void);

/* What the voice path did on the current audio link, counted from
 * voice_init(): packets reported sent by the host, intervals filled with
 * silence because no audio was waiting, intervals without a free TX buffer,
 * and packets that failed to encode or that the host refused to queue.
 */
struct voice_tx_stats {
	uint32_t sent;
	uint32_t fill;
	uint32_t nobuf;
	uint32_t err;
};

void voice_tx_stats(struct voice_tx_stats *out);

/* The part of voice_init() that failed last ("codec", "info", "interval",
 * "msbc_link", "mtu", "release", "register" or "connect"), or NULL.
 */
const char *voice_init_failed_step(void);

#endif /* _ZEPHYR_SAMPLES_CLASSIC_HANDSFREE_VOICE_H_ */
