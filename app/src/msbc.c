/*
 * Copyright (c) 2025 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* mSBC encoder for the uplink, reduced from the wrapper proposed for
 * samples/bluetooth/classic/common/msbc.c (encoder half only).
 */

#include <errno.h>
#include <string.h>

#include <zephyr/sys/util.h>

#include <sbc_encoder.h>

#include "msbc.h"

/* HFP 1.7, 5.7.2: H2 synchronization header, 0x01 then the sequence number pattern. */
#define MSBC_H2_SYNC       0x01U
#define MSBC_H2_HDR_LEN    2U
#define MSBC_PAD_LEN       1U
#define MSBC_BITRATE_KBPS  62U

BUILD_ASSERT(MSBC_H2_HDR_LEN + MSBC_SBC_FRAME_LEN + MSBC_PAD_LEN == MSBC_SCO_PKT_LEN,
	     "mSBC SCO packet layout must be 60 bytes");

static SBC_ENC_PARAMS enc_params;
static uint8_t msbc_seq;

/* H2 second byte: the two sequence bits, each doubled, cycle 00, 01, 10, 11. */
static const uint8_t msbc_h2_sn[] = {0x08U, 0x38U, 0xC8U, 0xF8U};

int msbc_link_parts(uint32_t pcm_samples, uint32_t mtu)
{
	uint32_t parts;

	if (pcm_samples == 0U || MSBC_PCM_SAMPLES % pcm_samples != 0U) {
		return -EINVAL;
	}

	parts = MSBC_PCM_SAMPLES / pcm_samples;
	if (MSBC_SCO_PKT_LEN % parts != 0U || mtu < MSBC_SCO_PKT_LEN / parts) {
		return -EINVAL;
	}

	return (int)parts;
}

/* The bytes of a part, and the rest of the packet with what of it was sent. */
static uint8_t split_len = MSBC_SCO_PKT_LEN;
static uint8_t split_rest[MSBC_SCO_PKT_LEN];
static uint8_t split_rest_len;
static uint8_t split_off;

void msbc_split_init(uint8_t parts)
{
	split_len = MSBC_SCO_PKT_LEN / parts;
	split_rest_len = 0U;
	split_off = 0U;
}

bool msbc_split_pending(void)
{
	return split_off < split_rest_len;
}

void msbc_split_first(struct net_buf *buf)
{
	split_rest_len = MSBC_SCO_PKT_LEN - split_len;
	split_off = 0U;
	if (split_rest_len > 0U) {
		memcpy(split_rest, net_buf_remove_mem(buf, split_rest_len), split_rest_len);
	}
}

void msbc_split_next(struct net_buf *buf)
{
	net_buf_add_mem(buf, &split_rest[split_off], split_len);
	split_off += split_len;
}

void msbc_enc_init(void)
{
	memset(&enc_params, 0, sizeof(enc_params));
	enc_params.Format = SBC_FORMAT_MSBC;
	enc_params.s16SamplingFreq = SBC_sf16000;
	enc_params.s16ChannelMode = SBC_MONO;
	enc_params.s16NumOfSubBands = SUB_BANDS_8;
	enc_params.s16NumOfBlocks = 15;
	enc_params.s16AllocationMethod = SBC_LOUDNESS;
	enc_params.u16BitRate = MSBC_BITRATE_KBPS;
	SBC_Encoder_Init(&enc_params);
	/* The init derives a bit pool from the bit rate; mSBC fixes it at 26. */
	enc_params.s16BitPool = 26;

	msbc_seq = 0;
}

static void msbc_h2(uint8_t *pkt)
{
	pkt[0] = MSBC_H2_SYNC;
	pkt[1] = msbc_h2_sn[msbc_seq];
	msbc_seq = (msbc_seq + 1U) & 0x03U;
}

int msbc_encode(const int16_t *pcm_in, uint8_t *pkt_out)
{
	uint32_t encoded;

	/* The packer skips the two reserved header bytes of an mSBC frame. */
	memset(pkt_out, 0, MSBC_SCO_PKT_LEN);
	encoded = SBC_Encode(&enc_params, (int16_t *)pcm_in, &pkt_out[MSBC_H2_HDR_LEN]);
	if (encoded != MSBC_SBC_FRAME_LEN) {
		return -EIO;
	}

	msbc_h2(pkt_out);
	return MSBC_SCO_PKT_LEN;
}

int msbc_encode_buf(const int16_t *pcm_in, struct net_buf *buf)
{
	int err;

	if (net_buf_tailroom(buf) < MSBC_SCO_PKT_LEN) {
		return -ENOMEM;
	}

	err = msbc_encode(pcm_in, net_buf_tail(buf));
	if (err < 0) {
		return err;
	}

	(void)net_buf_add(buf, MSBC_SCO_PKT_LEN);

	return err;
}

int msbc_pack_buf(const uint8_t *frame, struct net_buf *buf)
{
	uint8_t *pkt;

	if (net_buf_tailroom(buf) < MSBC_SCO_PKT_LEN) {
		return -ENOMEM;
	}

	pkt = net_buf_add(buf, MSBC_SCO_PKT_LEN);
	msbc_h2(pkt);
	memcpy(&pkt[MSBC_H2_HDR_LEN], frame, MSBC_SBC_FRAME_LEN);
	pkt[MSBC_SCO_PKT_LEN - MSBC_PAD_LEN] = 0U;
	return MSBC_SCO_PKT_LEN;
}
