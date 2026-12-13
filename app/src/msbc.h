/*
 * Copyright (c) 2025 SiFli Technologies(Nanjing) Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* mSBC encoder for the uplink, reduced from the wrapper proposed for
 * samples/bluetooth/classic/common/msbc.h (encoder half only), with
 * msbc_pack_buf() added for frames encoded ahead of time.
 */

#ifndef ZEPHYR_SAMPLES_CLASSIC_HANDSFREE_MSBC_H_
#define ZEPHYR_SAMPLES_CLASSIC_HANDSFREE_MSBC_H_

#include <stddef.h>
#include <stdint.h>

#include <zephyr/net_buf.h>

/** mSBC SCO packet size: 2-byte H2 + 57-byte SBC frame + 1 pad */
#define MSBC_SCO_PKT_LEN 60U

/** PCM samples consumed per mSBC frame (7.5 ms at 16 kHz) */
#define MSBC_PCM_SAMPLES 120U

/** Reset the encoder and the H2 sequence number. */
void msbc_enc_init(void);

/** Encode MSBC_PCM_SAMPLES mono samples into one MSBC_SCO_PKT_LEN byte SCO payload.
 *
 *  @return MSBC_SCO_PKT_LEN, or a negative errno.
 */
int msbc_encode(const int16_t *pcm_in, uint8_t *pkt_out);

/** Encode MSBC_PCM_SAMPLES mono samples and append the packet to buf.
 *
 *  The space is claimed only once the frame is in it: a failed encode leaves
 *  buf as it was, so that it does not go out as a packet of zeros.
 *
 *  @return MSBC_SCO_PKT_LEN, or a negative errno.
 */
int msbc_encode_buf(const int16_t *pcm_in, struct net_buf *buf);

/** Length of the SBC frame inside the packet. */
#define MSBC_SBC_FRAME_LEN 57U

/** Wrap one encoded MSBC_SBC_FRAME_LEN byte frame into an SCO payload and append
 *  it to buf. The H2 sequence number goes on from msbc_encode_buf().
 *
 *  @return MSBC_SCO_PKT_LEN, or -ENOMEM when buf has no room.
 */
int msbc_pack_buf(const uint8_t *frame, struct net_buf *buf);

#endif /* ZEPHYR_SAMPLES_CLASSIC_HANDSFREE_MSBC_H_ */
