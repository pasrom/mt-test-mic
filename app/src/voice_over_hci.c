/* voice_over_hci.c - voice implementation for Bluetooth Hands-Free Profile */

/*
 * SPDX-FileCopyrightText: Copyright 2026 NXP
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Modified from the Zephyr hands-free sample (samples/bluetooth/classic/handsfree). */


#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include <zephyr/drivers/i2s.h>
#include <zephyr/toolchain.h>
#include <zephyr/sys/ring_buffer.h>

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/classic/sco.h>
#include <zephyr/bluetooth/classic/hfp_hf.h>

#include "codec_tone.h"
#include "uplink.h"
#include "voice.h"
#if defined(CONFIG_APP_HFP_HF_MSBC_OVER_HCI)
#include "msbc.h"

/* The uplink hands out frames of the clip as they are packed. */
BUILD_ASSERT(MSBC_SBC_FRAME_LEN == FRAME_RING_FRAME_LEN);
#endif

static struct bt_sco_stream voice_stream;
static uint8_t selected_codec_id;
static voice_rx_cb_t rx_cb;
static uint8_t sco_mtu;
/* Audio bytes one new packet takes: one interval's for CVSD, a whole mSBC
 * frame's for mSBC, also on a link that sends it in parts.
 */
static uint32_t pcm_len;
static uint32_t pcm_samples;
static uint32_t sco_trans_interval; /* Unit is us */
static atomic_t flags;

static atomic_t tx_sent;
static atomic_t tx_fill;
static atomic_t tx_nobuf;
static atomic_t tx_err;

void voice_tx_stats(struct voice_tx_stats *out)
{
	out->sent = (uint32_t)atomic_get(&tx_sent);
	out->fill = (uint32_t)atomic_get(&tx_fill);
	out->nobuf = (uint32_t)atomic_get(&tx_nobuf);
	out->err = (uint32_t)atomic_get(&tx_err);
}

#define VOICE_OVER_HCI_STARTED 1

static K_KERNEL_STACK_MEMBER(voice_tx_thread_stack, CONFIG_VOICE_TX_THREAD_STACK_SIZE);
static K_KERNEL_STACK_MEMBER(voice_rx_thread_stack, CONFIG_VOICE_RX_THREAD_STACK_SIZE);

#define MAX_SAMPLE_FREQ      16000
#define MAX_SAMPLE_BIT_WIDTH 16
#define MAX_CHANNELS         1

#define SAMPLES_PER_BLOCK ((MAX_SAMPLE_FREQ * CONFIG_AUDIO_TRANSFER_INTERVAL / 1000) * MAX_CHANNELS)
#define BLOCK_SIZE     (MAX_SAMPLE_BIT_WIDTH * SAMPLES_PER_BLOCK / 8)

RING_BUF_DECLARE(sco_rx_ringbuf, (CONFIG_BT_SCO_RX_BUF_COUNT + 1) * BT_SCO_SDU_SIZE(UINT8_MAX));

RING_BUF_DECLARE(raw_rx_ringbuf, (CONFIG_BT_SCO_RX_BUF_COUNT + 1) * BLOCK_SIZE);
RING_BUF_DECLARE(raw_tx_ringbuf, (CONFIG_VOICE_BUFFERS + 1) * BLOCK_SIZE);

#if defined(CONFIG_APP_HFP_HF_MSBC_OVER_HCI)
/* The TX thread's buffer holds a whole mSBC frame's audio. */
BUILD_ASSERT(BLOCK_SIZE >= MSBC_PCM_SAMPLES * MAX_SAMPLE_BIT_WIDTH / 8);
#endif

static K_SEM_DEFINE(voice_tx_sem, 0, (CONFIG_VOICE_BUFFERS + 1) * BLOCK_SIZE);
static K_SEM_DEFINE(voice_rx_sem, 0, (CONFIG_BT_SCO_RX_BUF_COUNT + 1) * BLOCK_SIZE);

static K_MUTEX_DEFINE(voice_tx_mutex);
static K_MUTEX_DEFINE(voice_rx_mutex);

static void tx_pool_destroy(struct net_buf *buf)
{
	k_sem_give(&voice_tx_sem);
	net_buf_destroy(buf);
}

NET_BUF_POOL_FIXED_DEFINE(tx_pool, CONFIG_VOICE_BUFFERS + 1, BT_SCO_SDU_SIZE(UINT8_MAX),
			  CONFIG_BT_CONN_TX_USER_DATA_SIZE, tx_pool_destroy);

static void cvsd_decode(uint8_t *data, uint32_t len)
{
	uint32_t added_len;

	/* Currently, only supports controller-offload mode. */
	added_len = ring_buf_put(&raw_rx_ringbuf, data, len);
	if (added_len != len) {
		printk("Raw RX ring buffer overflow\n");
	}
}

static void voice_rx_task(void *p1, void *p2, void *p3)
{
	uint32_t required_len;
	uint32_t len;
	uint8_t *data;
	bool is_started = true;
	static uint8_t temp_buffer[MAX(BLOCK_SIZE, BT_SCO_SDU_SIZE(UINT8_MAX))];

	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	while (true) {
		(void)k_sem_take(&voice_rx_sem, K_MSEC(CONFIG_AUDIO_TRANSFER_INTERVAL));

		if (!atomic_test_bit(&flags, VOICE_OVER_HCI_STARTED)) {
			k_mutex_lock(&voice_rx_mutex, K_FOREVER);
			ring_buf_reset(&sco_rx_ringbuf);
			k_mutex_unlock(&voice_rx_mutex);
			ring_buf_reset(&raw_rx_ringbuf);
			is_started = true;
			continue;
		}

		/* Only support controller-offload case. The PCM data is already decoded by
		 * controller, then the required length is total bytes of the samples. Otherwise,
		 * the required length is the total bytes of the encoded data (It is pcm_samples
		 * both for CVSD and mSBC).
		 * TODO: Need to update required_len calculation for host-offload case both for
		 * CVSD and mSBC.
		 */
		required_len = pcm_samples * MAX_SAMPLE_BIT_WIDTH / 8;

		k_mutex_lock(&voice_rx_mutex, K_FOREVER);
		len = ring_buf_size_get(&sco_rx_ringbuf);
		if (len < required_len) {
			k_mutex_unlock(&voice_rx_mutex);
			continue;
		}

		len = ring_buf_get_ptr(&sco_rx_ringbuf, &data, 0);
		if (len < required_len) {
			uint32_t offset = len;

			memcpy(&temp_buffer[0], data, len);
			len = ring_buf_get_ptr(&sco_rx_ringbuf, &data, offset);
			memcpy(&temp_buffer[offset], data, required_len - offset);
			data = temp_buffer;
		}
		k_mutex_unlock(&voice_rx_mutex);

		if (selected_codec_id == BT_HFP_HF_CODEC_CVSD) {
			cvsd_decode(data, required_len);
		}

		k_mutex_lock(&voice_rx_mutex, K_FOREVER);
		ring_buf_consume(&sco_rx_ringbuf, required_len);
		k_mutex_unlock(&voice_rx_mutex);

		len = ring_buf_size_get(&raw_rx_ringbuf);
		if (is_started && len < (BLOCK_SIZE * 2)) {
			continue;
		}

		is_started = false;

		if (len >= BLOCK_SIZE) {
			len = ring_buf_get_ptr(&raw_rx_ringbuf, &data, 0);
			if (len < BLOCK_SIZE) {
				uint32_t offset = len;

				memcpy(&temp_buffer[0], data, len);
				len = ring_buf_get_ptr(&raw_rx_ringbuf, &data, offset);
				memcpy(&temp_buffer[offset], data, BLOCK_SIZE - offset);
				data = temp_buffer;
			}

			if (rx_cb != NULL) {
				rx_cb(data, BLOCK_SIZE);
			}
			ring_buf_consume(&raw_rx_ringbuf, BLOCK_SIZE);
		}

		k_yield();
	}
}

static void cvsd_encode(struct net_buf *buf, const uint8_t *data, uint32_t len)
{
	/* Currently, only supports controller-offload mode. */
	len = MIN(len, sco_mtu);
	net_buf_add_mem(buf, data, len);
}

/* pcm_len bytes of audio from the TX ring buffer, through temp where they
 * wrap, or silence in temp when there are fewer: returns true for silence.
 * The caller consumes them once they are encoded.
 */
static bool pcm_take(uint8_t *temp, uint8_t **data)
{
	uint32_t len;
	bool silence = false;

	k_mutex_lock(&voice_tx_mutex, K_FOREVER);
	len = ring_buf_size_get(&raw_tx_ringbuf);
	if (len < pcm_len) {
		silence = true;
		atomic_inc(&tx_fill);
	}

	if (!silence) {
		len = ring_buf_get_ptr(&raw_tx_ringbuf, data, 0);
		if (len < pcm_len) {
			uint32_t offset = len;

			memcpy(&temp[0], *data, len);
			len = ring_buf_get_ptr(&raw_tx_ringbuf, data, offset);
			memcpy(&temp[offset], *data, pcm_len - offset);
			*data = temp;
		}
	} else {
		memset(temp, 0, pcm_len);
		*data = temp;
	}
	k_mutex_unlock(&voice_tx_mutex);

	return silence;
}

static void voice_tx_task(void *p1, void *p2, void *p3)
{
	struct net_buf *tx_buf = NULL;
	uint32_t len;
	uint8_t *data;
	int err;
	k_timeout_t timeout = K_FOREVER;
	int64_t last_sent_time = 0;
	int64_t current_time;
	int64_t delta_time;
	bool is_silence_data = false;
	static uint8_t temp_buffer[BLOCK_SIZE];
	/* What the mSBC uplink sends, kept over the parts of its packet; a
	 * clip frame is counted once the last part was sent.
	 */
	enum uplink_src src = UPLINK_SRC_TONE;
	uint32_t gen = 0U;

	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	while (true) {
		/* A new packet takes audio; the later parts of one do not. */
		bool fresh = true;
		bool pkt_done = true;

		(void)k_sem_take(&voice_tx_sem, timeout);

		if (!atomic_test_bit(&flags, VOICE_OVER_HCI_STARTED)) {
			net_buf_drop(&tx_buf);
			k_mutex_lock(&voice_tx_mutex, K_FOREVER);
			ring_buf_reset(&raw_tx_ringbuf);
			k_mutex_unlock(&voice_tx_mutex);
			timeout = K_FOREVER;
			last_sent_time = 0;
			is_silence_data = false;
			continue;
		}

		if (tx_buf == NULL) {
			tx_buf = net_buf_alloc(&tx_pool, K_MSEC(CONFIG_AUDIO_TRANSFER_INTERVAL));
			if (tx_buf == NULL) {
				atomic_val_t n = atomic_inc(&tx_nobuf);

				/* The first time, then every 100th: at most a line a
				 * second while no buffer comes back.
				 */
				if (n % 100 == 0) {
					printk("voice: no TX buffer within %u ms (%ld times)\n",
					       CONFIG_AUDIO_TRANSFER_INTERVAL, (long)n + 1);
				}
				continue;
			}
			net_buf_reserve(tx_buf, BT_SCO_CHAN_SEND_RESERVE);
		}

		k_mutex_lock(&voice_tx_mutex, K_FOREVER);
		len = ring_buf_size_get(&raw_tx_ringbuf);
		k_mutex_unlock(&voice_tx_mutex);
		if (last_sent_time == 0 && len < (BLOCK_SIZE * 2)) {
			continue;
		}

		current_time = k_uptime_get();
		if (last_sent_time == 0) {
			last_sent_time = current_time * 1000;
		}

		delta_time = current_time * 1000 - last_sent_time;
		if (delta_time < sco_trans_interval) {
			timeout = K_NSEC((sco_trans_interval - delta_time)  * 1000);
			continue;
		}

		delta_time = delta_time - sco_trans_interval;
		if (delta_time > sco_trans_interval) {
			timeout = K_NO_WAIT;
		} else {
			timeout = K_NSEC((sco_trans_interval - delta_time) * 1000);
		}

#if defined(CONFIG_APP_HFP_HF_MSBC_OVER_HCI)
		fresh = selected_codec_id != BT_HFP_HF_CODEC_MSBC || !msbc_split_pending();
#endif
		if (fresh) {
			src = UPLINK_SRC_TONE;
			gen = 0U;
			is_silence_data = pcm_take(temp_buffer, &data);
		}

		if (selected_codec_id == BT_HFP_HF_CODEC_CVSD) {
			cvsd_encode(tx_buf, data, pcm_len);
		}
#if defined(CONFIG_APP_HFP_HF_MSBC_OVER_HCI)
		if (selected_codec_id == BT_HFP_HF_CODEC_MSBC && !fresh) {
			msbc_split_next(tx_buf);
		} else if (selected_codec_id == BT_HFP_HF_CODEC_MSBC) {
			static uint8_t frame[MSBC_SBC_FRAME_LEN];
			struct tone_cfg tone;

			codec_tone_get(&tone);
			src = uplink_next(frame, tone_held(&tone, k_uptime_get()), &gen);
			switch (src) {
			case UPLINK_SRC_FRAME:
				err = msbc_pack_buf(frame, tx_buf);
				break;
			case UPLINK_SRC_SILENCE:
				memset(temp_buffer, 0, pcm_len);
				err = msbc_encode_buf((const int16_t *)temp_buffer, tx_buf);
				break;
			default:
				err = msbc_encode_buf((const int16_t *)data, tx_buf);
				break;
			}
			if (err < 0) {
				atomic_inc(&tx_err);
				printk("mSBC encode failed: %d\n", err);
			} else {
				/* The first part goes now, the rest in the next intervals. */
				msbc_split_first(tx_buf);
			}
		}
		pkt_done = !msbc_split_pending();
#endif

		if (fresh && !is_silence_data) {
			k_mutex_lock(&voice_tx_mutex, K_FOREVER);
			ring_buf_consume(&raw_tx_ringbuf, pcm_len);
			k_mutex_unlock(&voice_tx_mutex);
		}

		if (tx_buf->len == 0U) {
			/* Nothing was encoded: skip this interval. */
			net_buf_unref(tx_buf);
		} else {
			err = bt_sco_stream_send(&voice_stream, tx_buf);
			if (err < 0) {
				atomic_inc(&tx_err);
				net_buf_unref(tx_buf);
				printk("Failed to send SCO data: %d\n", err);
				/* A clip frame with a part lost does not count as sent. */
				src = UPLINK_SRC_TONE;
			} else if (src == UPLINK_SRC_FRAME && pkt_done) {
				uplink_sent(gen);
			}
		}

		last_sent_time += sco_trans_interval;
		tx_buf = NULL;
		is_silence_data = false;

		k_yield();
	}
}

static void voice_rx_cb(struct bt_sco_stream *stream, uint8_t flag, struct net_buf *buf)
{
	uint32_t added_len;

	ARG_UNUSED(stream);

	if (!atomic_test_bit(&flags, VOICE_OVER_HCI_STARTED)) {
		return;
	}

	if (selected_codec_id != BT_HFP_HF_CODEC_CVSD) {
		/* No mSBC decoder: the downlink is dropped. */
		return;
	}

	if (flag != BT_HCI_SCO_CORRECTLY_RECEIVED) {
		printk("Invalid SCO data, flag: %u\n", flag);
		return;
	}

	k_mutex_lock(&voice_rx_mutex, K_FOREVER);
	if (ring_buf_space_get(&sco_rx_ringbuf) < buf->len) {
		k_mutex_unlock(&voice_rx_mutex);
		printk("sco_rx_ringbuf is full, dropping data\n");
		return;
	}
	added_len = ring_buf_put(&sco_rx_ringbuf, buf->data, buf->len);
	k_mutex_unlock(&voice_rx_mutex);
	if (added_len != buf->len) {
		printk("sco_rx_ringbuf overflow\n");
	}
	k_sem_give(&voice_rx_sem);
}

static void voice_tx_cb(struct bt_sco_stream *stream)
{
	ARG_UNUSED(stream);
	/* A packet went out: bt_sco_stream_send() only queued it. */
	atomic_inc(&tx_sent);
}

/* The part of voice_init() that failed last. */
static const char *init_step;

static int init_failed(const char *step, int err)
{
	init_step = step;
	return err;
}

const char *voice_init_failed_step(void)
{
	return init_step;
}

int voice_init(struct bt_conn *sco_conn, uint8_t air_mode, uint8_t codec_id)
{
	struct bt_conn_info info;
	uint16_t frequency;
	int err;
	uint32_t interval;

	static const struct bt_sco_stream_ops ops = {
		.recv = voice_rx_cb,
		.sent = voice_tx_cb,
	};
	static struct k_thread voice_tx_thread;
	static k_tid_t voice_tx_thread_id;
	static struct k_thread voice_rx_thread;
	static k_tid_t voice_rx_thread_id;

	if (air_mode == BT_HCI_CODING_FORMAT_CVSD) {
		frequency = 8; /* KHz*/
		codec_id = BT_HFP_HF_CODEC_CVSD;
	} else if (IS_ENABLED(CONFIG_APP_HFP_HF_MSBC_OVER_HCI) &&
		   air_mode == BT_HCI_CODING_FORMAT_TRANSPARENT &&
		   codec_id == BT_HFP_HF_CODEC_MSBC) {
		frequency = 16; /* KHz*/
	} else {
		return init_failed("codec", -EINVAL);
	}

	err = bt_conn_get_info(sco_conn, &info);
	if (err != 0) {
		printk("Failed to get sco conn %p info\n", sco_conn);
		return init_failed("info", err);
	}

	sco_mtu = info.sco.mtu;
	if (info.sco.link_type == BT_HCI_SCO) {
		pcm_samples = 6 * 625 * frequency / 1000;
		sco_trans_interval = 6 * 625;
	} else {
		pcm_samples = info.sco.interval * 625 * frequency / 1000;
		sco_trans_interval = info.sco.interval * 625;
	}

	interval = (CONFIG_AUDIO_TRANSFER_INTERVAL * 1000U);
	if (sco_trans_interval > interval) {
		printk("SCO interval is too large %u us> %u us\n", sco_trans_interval, interval);
		return init_failed("interval", -EINVAL);
	}

	pcm_len = pcm_samples * MAX_SAMPLE_BIT_WIDTH / 8;
	/* This check applies only to the controller-offload scenario. It should not be necessary
	 * for non-controller-offload modes; therefore, corresponding modifications will be
	 * required here when support for non-controller-offload modes is added later.
	 */
#if defined(CONFIG_APP_HFP_HF_MSBC_OVER_HCI)
	if (codec_id == BT_HFP_HF_CODEC_MSBC) {
		/* One 60-byte mSBC packet carries 120 samples: whole on a 7.5 ms
		 * link, in halves on a 3.75 ms one.
		 */
		err = msbc_link_parts(pcm_samples, sco_mtu);
		if (err < 0) {
			printk("mSBC needs %u samples per interval or a whole fraction, "
			       "and MTU >= that part of %u bytes (%u samples, MTU %u)\n",
			       MSBC_PCM_SAMPLES, MSBC_SCO_PKT_LEN, pcm_samples, sco_mtu);
			return init_failed("msbc_link", err);
		}
		msbc_split_init((uint8_t)err);
		pcm_len = MSBC_PCM_SAMPLES * MAX_SAMPLE_BIT_WIDTH / 8;
		msbc_enc_init();
		uplink_sco_started();
	} else
#endif
	if (pcm_len > sco_mtu) {
		printk("PCM chunk exceeds SCO MTU (%u > %u)\n", pcm_len, sco_mtu);
		return init_failed("mtu", -EMSGSIZE);
	}

	printk("voice: codec %u, %u samples per %u us, SCO MTU %u\n", codec_id, pcm_samples,
	       sco_trans_interval, sco_mtu);

	selected_codec_id = codec_id;
	atomic_clear(&tx_sent);
	atomic_clear(&tx_fill);
	atomic_clear(&tx_nobuf);
	atomic_clear(&tx_err);

	k_mutex_lock(&voice_tx_mutex, K_FOREVER);
	ring_buf_reset(&raw_tx_ringbuf);
	k_mutex_unlock(&voice_tx_mutex);

	k_mutex_lock(&voice_rx_mutex, K_FOREVER);
	ring_buf_reset(&sco_rx_ringbuf);
	k_mutex_unlock(&voice_rx_mutex);

	if (voice_stream.sco != NULL) {
		/* Left over from a link whose release failed in voice_deinit():
		 * released before the callbacks are registered again.
		 */
		err = bt_sco_stream_disconnect(&voice_stream);
		printk("SCO stream still held by the last link: released (err %d)\n", err);
		if (err != 0) {
			return init_failed("release", err);
		}
	}

	err = bt_sco_stream_cb_register(&voice_stream, &ops);
	if (err != 0) {
		printk("Failed to register SCO stream callbacks: %d\n", err);
		return init_failed("register", err);
	}

	err = bt_sco_stream_connect(sco_conn, &voice_stream);
	if (err != 0) {
		printk("Failed to connect SCO stream: %d\n", err);
		return init_failed("connect", err);
	}

	if (voice_rx_thread_id == NULL) {
		voice_rx_thread_id = k_thread_create(&voice_rx_thread, voice_rx_thread_stack,
						   K_KERNEL_STACK_SIZEOF(voice_rx_thread_stack),
						   voice_rx_task, NULL, NULL, NULL,
						   CONFIG_VOICE_RX_THREAD_PRIO, 0,
						   K_NO_WAIT);
		k_thread_name_set(voice_rx_thread_id, "HFP VOICE RX");
	}

	if (voice_tx_thread_id == NULL) {
		voice_tx_thread_id = k_thread_create(&voice_tx_thread, voice_tx_thread_stack,
						   K_KERNEL_STACK_SIZEOF(voice_tx_thread_stack),
						   voice_tx_task, NULL, NULL, NULL,
						   CONFIG_VOICE_TX_THREAD_PRIO, 0,
						   K_NO_WAIT);
		k_thread_name_set(voice_tx_thread_id, "HFP VOICE TX");
	}

	atomic_set_bit(&flags, VOICE_OVER_HCI_STARTED);
	return 0;
}

int voice_tx(const uint8_t *data, uint32_t len)
{
	static uint8_t mono_pcm_buf[BLOCK_SIZE];
	uint32_t added_len;

	if (len != (BLOCK_SIZE * 2)) {
		printk("Invalid data len %u != %u\n", len, BLOCK_SIZE * 2);
		return -EINVAL;
	}

	if (!atomic_test_bit(&flags, VOICE_OVER_HCI_STARTED)) {
		printk("Stream has been stopped\n");
		return -ENOTCONN;
	}

	/* Covert stereo to mono PCM data */
	for (uint32_t i = 0; i < BLOCK_SIZE; i += 2) {
		uint16_t *dst;
		uint16_t *src;

		dst = (uint16_t *)&mono_pcm_buf[i];
		src = (uint16_t *)&data[i * 2 + 2];

		*dst = (uint16_t)(*src);
	}

	k_mutex_lock(&voice_tx_mutex, K_FOREVER);
	if (ring_buf_space_get(&raw_tx_ringbuf) < BLOCK_SIZE) {
		k_mutex_unlock(&voice_tx_mutex);
		printk("raw_tx_ringbuf full, dropping data\n");
		return 0;
	}

	added_len = ring_buf_put(&raw_tx_ringbuf, mono_pcm_buf, BLOCK_SIZE);
	k_mutex_unlock(&voice_tx_mutex);
	if (added_len != BLOCK_SIZE) {
		printk("raw_tx_ringbuf overflow\n");
	}

	k_sem_give(&voice_tx_sem);
	return 0;
}

int voice_rx_start(voice_rx_cb_t cb)
{
	rx_cb = cb;
	return 0;
}

int voice_rx_stop(void)
{
	return 0;
}

int voice_deinit(void)
{
	int err;

	atomic_clear_bit(&flags, VOICE_OVER_HCI_STARTED);

	/* A stream that stays tied to the old link refuses every later one
	 * (-EBUSY). If it cannot be released now, voice_init() releases it
	 * before the next link; its callbacks stay registered until then, as
	 * they may not be unregistered while it is connected.
	 */
	err = bt_sco_stream_disconnect(&voice_stream);
	if (err == -ENOTCONN) {
		/* voice_init() failed before it connected the stream. */
		err = 0;
	} else if (err != 0) {
		printk("Failed to disconnect SCO stream: %d; released before the next link\n",
		       err);
		return err;
	}

	err = bt_sco_stream_cb_unregister(&voice_stream);
	if (err != 0) {
		printk("Failed to unregister SCO stream callbacks: %d\n", err);
	}

	return err;
}
