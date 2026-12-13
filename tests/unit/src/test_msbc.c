/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <math.h>
#include <string.h>

#include <zephyr/net_buf.h>
#include <zephyr/ztest.h>

#include <oi_codec_sbc.h>

#include "msbc.h"
#include "tone.h"

#define FRAMES 200

ZTEST_SUITE(msbc, NULL, NULL, NULL, NULL, NULL);

NET_BUF_POOL_DEFINE(pkt_pool, 1, MSBC_SCO_PKT_LEN, 0, NULL);

static int16_t pcm[FRAMES * MSBC_PCM_SAMPLES];
static int16_t out[FRAMES * MSBC_PCM_SAMPLES];
static uint8_t pkt[FRAMES][MSBC_SCO_PKT_LEN];

static void encode_tone(uint32_t hz, uint16_t amp)
{
	struct tone_cfg cfg = {.freq_hz = hz, .amplitude = amp};
	float phase = 0.0f;

	tone_fill(&phase, &cfg, 16000, 0, pcm, ARRAY_SIZE(pcm));
	/* Not zero, so that a byte the encoder leaves alone shows. */
	memset(pkt, 0xff, sizeof(pkt));
	msbc_enc_init();
	for (int i = 0; i < FRAMES; i++) {
		zassert_equal(msbc_encode(&pcm[i * MSBC_PCM_SAMPLES], pkt[i]), MSBC_SCO_PKT_LEN);
	}
}

ZTEST(msbc, test_packet_layout)
{
	static const uint8_t h2[] = {0x08, 0x38, 0xc8, 0xf8};

	encode_tone(1000, 8000);
	for (int i = 0; i < FRAMES; i++) {
		zassert_equal(pkt[i][0], 0x01, "frame %d", i);
		zassert_equal(pkt[i][1], h2[i % 4], "frame %d", i);
		/* mSBC sync word, then the 57-byte frame, then one pad byte. */
		zassert_equal(pkt[i][2], 0xad, "frame %d", i);
		zassert_equal(pkt[i][MSBC_SCO_PKT_LEN - 1], 0x00, "frame %d", i);
	}

	/* A new stream starts the sequence over. */
	msbc_enc_init();
	zassert_equal(msbc_encode(pcm, pkt[0]), MSBC_SCO_PKT_LEN);
	zassert_equal(pkt[0][1], 0x08);
}

ZTEST(msbc, test_roundtrip)
{
	static OI_CODEC_SBC_DECODER_CONTEXT ctx;
	static uint32_t scratch[CODEC_DATA_WORDS(1, SBC_CODEC_FAST_FILTER_BUFFERS)];
	double sum = 0.0;
	uint32_t changes = 0;
	/* Skip the codec delay at the start. */
	const size_t from = 10 * MSBC_PCM_SAMPLES;
	size_t n = 0;

	encode_tone(1000, 8000);

	zassert_equal(OI_CODEC_SBC_DecoderReset(&ctx, scratch, sizeof(scratch), 1, 1, FALSE),
		      OI_OK);
	zassert_equal(OI_CODEC_SBC_DecoderConfigureMSbc(&ctx), OI_OK);

	for (int i = 0; i < FRAMES; i++) {
		const OI_BYTE *frame = &pkt[i][2];
		uint32_t len = MSBC_SCO_PKT_LEN - 2;
		uint32_t pcm_bytes = MSBC_PCM_SAMPLES * sizeof(int16_t);

		zassert_equal(OI_CODEC_SBC_DecodeFrame(&ctx, &frame, &len,
						       &out[i * MSBC_PCM_SAMPLES], &pcm_bytes),
			      OI_OK, "frame %d", i);
		zassert_equal(pcm_bytes, MSBC_PCM_SAMPLES * sizeof(int16_t));
	}

	for (size_t i = from; i < ARRAY_SIZE(out); i++) {
		sum += (double)out[i] * out[i];
		if (i > from && (out[i - 1] < 0) != (out[i] < 0)) {
			changes++;
		}
		n++;
	}

	/* 1000 Hz, and the level of the input: 8000 peak is -15.3 dBFS RMS. */
	zassert_within(changes * 16000U / n / 2U, 1000, 5);
	zassert_within(20.0 * log10(sqrt(sum / n) / 32768.0), -15.3, 0.5);
}

ZTEST(msbc, test_encode_buf_appends_packet)
{
	struct net_buf *buf = net_buf_alloc(&pkt_pool, K_NO_WAIT);

	zassert_not_null(buf);
	msbc_enc_init();
	zassert_equal(msbc_encode_buf(pcm, buf), MSBC_SCO_PKT_LEN);
	zassert_equal(buf->len, MSBC_SCO_PKT_LEN);
	zassert_equal(buf->data[0], 0x01);

	/* No room for a second packet: refused, nothing claimed. */
	zassert_equal(msbc_encode_buf(pcm, buf), -ENOMEM);
	zassert_equal(buf->len, MSBC_SCO_PKT_LEN);
	net_buf_unref(buf);
}

ZTEST(msbc, test_pack_buf_wraps_a_prepared_frame)
{
	static const uint8_t h2_sn[] = {0x08, 0x38, 0xc8, 0xf8};
	uint8_t frame[MSBC_SBC_FRAME_LEN];
	struct net_buf *buf;

	for (size_t i = 0; i < sizeof(frame); i++) {
		frame[i] = (uint8_t)(0xad + i);
	}

	msbc_enc_init();
	/* Encoded and prepared frames share one H2 sequence. */
	for (int i = 0; i < 6; i++) {
		buf = net_buf_alloc(&pkt_pool, K_NO_WAIT);
		zassert_not_null(buf);
		/* Not zero, so that a pad byte left alone shows. */
		memset(net_buf_tail(buf), 0xff, net_buf_tailroom(buf));
		if (i == 2) {
			zassert_equal(msbc_encode_buf(pcm, buf), MSBC_SCO_PKT_LEN);
		} else {
			zassert_equal(msbc_pack_buf(frame, buf), MSBC_SCO_PKT_LEN);
			zassert_mem_equal(&buf->data[2], frame, sizeof(frame));
			zassert_equal(buf->data[MSBC_SCO_PKT_LEN - 1], 0);
		}
		zassert_equal(buf->len, MSBC_SCO_PKT_LEN);
		zassert_equal(buf->data[0], 0x01);
		zassert_equal(buf->data[1], h2_sn[i % 4], "packet %d", i);

		/* No room for a second packet: refused, nothing claimed. */
		zassert_equal(msbc_pack_buf(frame, buf), -ENOMEM);
		zassert_equal(buf->len, MSBC_SCO_PKT_LEN);
		net_buf_unref(buf);
	}
}
