/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>

#include <zephyr/net_buf.h>
#include <zephyr/ztest.h>

#include <sbc_encoder.h>

#include "msbc.h"

/* Stand-in encoder: produces no frame. */
void SBC_Encoder_Init(SBC_ENC_PARAMS *params)
{
	ARG_UNUSED(params);
}

uint32_t SBC_Encode(SBC_ENC_PARAMS *params, int16_t *input, uint8_t *output)
{
	ARG_UNUSED(params);
	ARG_UNUSED(input);
	/* Garbage where the frame would go, to see that none of it is claimed. */
	output[0] = 0x5a;
	return 0;
}

NET_BUF_POOL_DEFINE(pkt_pool, 1, MSBC_SCO_PKT_LEN, 0, NULL);

ZTEST_SUITE(msbc_error, NULL, NULL, NULL, NULL, NULL);

ZTEST(msbc_error, test_failed_encode_sends_nothing)
{
	static int16_t pcm[MSBC_PCM_SAMPLES];
	static uint8_t pkt[MSBC_SCO_PKT_LEN];
	struct net_buf *buf = net_buf_alloc(&pkt_pool, K_NO_WAIT);

	zassert_not_null(buf);
	msbc_enc_init();
	zassert_equal(msbc_encode(pcm, pkt), -EIO);
	zassert_equal(msbc_encode_buf(pcm, buf), -EIO);
	/* Nothing claimed: the caller skips this interval instead of sending zeros. */
	zassert_equal(buf->len, 0);
	net_buf_unref(buf);
}
