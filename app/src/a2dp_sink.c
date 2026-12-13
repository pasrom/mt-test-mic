/*
 * Copyright 2024-2025 NXP
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * A2DP sink next to the hands-free unit, so that the peer sees a headset
 * that plays media. The media is counted and dropped; only the stream
 * state is of interest. The SDP record and the configuration request
 * follow the Zephyr sample samples/bluetooth/classic/a2dp_sink.
 */

#include <stdio.h>

#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/classic/a2dp_codec_sbc.h>
#include <zephyr/bluetooth/classic/a2dp.h>
#include <zephyr/bluetooth/classic/sdp.h>

#include "a2dp_sink.h"

#define A2DP_VERSION 0x0104

BT_A2DP_SBC_SINK_EP_DEFAULT(sbc_sink_ep);
static struct bt_a2dp_stream sbc_stream;

static uint32_t rx_packets;
static uint32_t rx_bytes;
static uint32_t rate_hz;
static bool streaming;

static struct bt_sdp_attribute a2dp_sink_attrs[] = {
	BT_SDP_NEW_SERVICE,
	BT_SDP_LIST(
		BT_SDP_ATTR_SVCLASS_ID_LIST,
		BT_SDP_TYPE_SIZE_VAR(BT_SDP_SEQ8, 3),
		BT_SDP_DATA_ELEM_LIST(
		{
			BT_SDP_TYPE_SIZE(BT_SDP_UUID16),
			BT_SDP_ARRAY_16(BT_SDP_AUDIO_SINK_SVCLASS)
		},
		)
	),
	BT_SDP_LIST(
		BT_SDP_ATTR_PROTO_DESC_LIST,
		BT_SDP_TYPE_SIZE_VAR(BT_SDP_SEQ8, 16),
		BT_SDP_DATA_ELEM_LIST(
		{
			BT_SDP_TYPE_SIZE_VAR(BT_SDP_SEQ8, 6),
			BT_SDP_DATA_ELEM_LIST(
			{
				BT_SDP_TYPE_SIZE(BT_SDP_UUID16),
				BT_SDP_ARRAY_16(BT_SDP_PROTO_L2CAP)
			},
			{
				BT_SDP_TYPE_SIZE(BT_SDP_UINT16),
				BT_SDP_ARRAY_16(BT_UUID_AVDTP_VAL)
			},
			)
		},
		{
			BT_SDP_TYPE_SIZE_VAR(BT_SDP_SEQ8, 6),
			BT_SDP_DATA_ELEM_LIST(
			{
				BT_SDP_TYPE_SIZE(BT_SDP_UUID16),
				BT_SDP_ARRAY_16(BT_UUID_AVDTP_VAL)
			},
			{
				BT_SDP_TYPE_SIZE(BT_SDP_UINT16),
				BT_SDP_ARRAY_16(AVDTP_VERSION)
			},
			)
		},
		)
	),
	BT_SDP_LIST(
		BT_SDP_ATTR_PROFILE_DESC_LIST,
		BT_SDP_TYPE_SIZE_VAR(BT_SDP_SEQ8, 8),
		BT_SDP_DATA_ELEM_LIST(
		{
			BT_SDP_TYPE_SIZE_VAR(BT_SDP_SEQ8, 6),
			BT_SDP_DATA_ELEM_LIST(
			{
				BT_SDP_TYPE_SIZE(BT_SDP_UUID16),
				BT_SDP_ARRAY_16(BT_SDP_ADVANCED_AUDIO_SVCLASS)
			},
			{
				BT_SDP_TYPE_SIZE(BT_SDP_UINT16),
				BT_SDP_ARRAY_16(A2DP_VERSION)
			},
			)
		},
		)
	),
	BT_SDP_SERVICE_NAME("A2DPSink"),
	BT_SDP_SUPPORTED_FEATURES(0x0001U),
};

static struct bt_sdp_record a2dp_sink_rec = BT_SDP_RECORD(a2dp_sink_attrs);

static void stream_configured(struct bt_a2dp_stream *stream)
{
	printk("A2DP: configured, %u Hz\n", rate_hz);
}

static void stream_established(struct bt_a2dp_stream *stream)
{
	printk("A2DP: established\n");
}

static void stream_released(struct bt_a2dp_stream *stream)
{
	streaming = false;
	printk("A2DP: released\n");
}

static void stream_started(struct bt_a2dp_stream *stream)
{
	streaming = true;
	printk("A2DP: started at %lld ms\n", k_uptime_get());
}

static void stream_suspended(struct bt_a2dp_stream *stream)
{
	streaming = false;
	printk("A2DP: suspended at %lld ms, %u packets, %u bytes so far\n", k_uptime_get(),
	       rx_packets, rx_bytes);
}

static void stream_recv(struct bt_a2dp_stream *stream, struct net_buf *buf, uint16_t seq_num,
			uint32_t ts)
{
	rx_packets++;
	rx_bytes += buf->len;
}

static struct bt_a2dp_stream_ops stream_ops = {
	.configured = stream_configured,
	.established = stream_established,
	.released = stream_released,
	.started = stream_started,
	.suspended = stream_suspended,
	.recv = stream_recv,
};

static void a2dp_connected(struct bt_a2dp *a2dp, int err)
{
	printk("A2DP: connected (err %d)\n", err);
}

static void a2dp_disconnected(struct bt_a2dp *a2dp)
{
	streaming = false;
	printk("A2DP: disconnected\n");
}

static void set_rate(struct bt_a2dp_codec_cfg *codec_cfg)
{
	rate_hz = bt_a2dp_sbc_get_sampling_frequency(
		(struct bt_a2dp_codec_sbc_params *)&codec_cfg->codec_config->codec_ie[0]);
}

static int a2dp_config_req(struct bt_a2dp *a2dp, struct bt_a2dp_ep *ep,
			   struct bt_a2dp_codec_cfg *codec_cfg, struct bt_a2dp_stream **stream,
			   uint8_t *rsp_err_code)
{
	set_rate(codec_cfg);
	bt_a2dp_stream_cb_register(&sbc_stream, &stream_ops);
	*stream = &sbc_stream;
	*rsp_err_code = 0;
	return 0;
}

static int a2dp_reconfig_req(struct bt_a2dp_stream *stream, struct bt_a2dp_codec_cfg *codec_cfg,
			     uint8_t *rsp_err_code)
{
	set_rate(codec_cfg);
	*rsp_err_code = 0;
	return 0;
}

static struct bt_a2dp_cb a2dp_cb = {
	.connected = a2dp_connected,
	.disconnected = a2dp_disconnected,
	.config_req = a2dp_config_req,
	.reconfig_req = a2dp_reconfig_req,
};

int a2dp_sink_init(void)
{
	int err;

	err = bt_sdp_register_service(&a2dp_sink_rec);
	if (err) {
		return err;
	}

	err = bt_a2dp_register_ep(&sbc_sink_ep, BT_AVDTP_AUDIO, BT_AVDTP_SINK);
	if (err == 0) {
		err = bt_a2dp_register_cb(&a2dp_cb);
	}
	if (err) {
		(void)bt_sdp_unregister_service(&a2dp_sink_rec);
	}
	return err;
}

void a2dp_sink_status(char *buf, size_t size)
{
	(void)snprintf(buf, size, " a2dp=%s a2dp_hz=%u a2dp_packets=%u a2dp_bytes=%u",
		       streaming ? "streaming" : "idle", rate_hz, rx_packets, rx_bytes);
}
