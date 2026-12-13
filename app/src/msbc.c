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
