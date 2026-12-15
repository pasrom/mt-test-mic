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

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/net_buf.h>

/** mSBC SCO packet size: 2-byte H2 + 57-byte SBC frame + 1 pad */
#define MSBC_SCO_PKT_LEN 60U

/** PCM samples consumed per mSBC frame (7.5 ms at 16 kHz) */
#define MSBC_PCM_SAMPLES 120U

/** Number of SCO packets one mSBC packet is split into on a link that carries
 *  pcm_samples samples per interval with an SCO MTU of mtu: 1 on a 7.5 ms
 *  link (HFP T2), 2 on a 3.75 ms link (HFP T1). The H2 header lets the
 *  receiver find the packet again.
 *
 *  @return The number of parts, or -EINVAL when the link does not carry a whole
 *	    fraction of a packet per interval or the MTU cannot hold one part.
 */
int msbc_link_parts(uint32_t pcm_samples, uint32_t mtu);

/** Send each packet in parts parts, as msbc_link_parts() gave them; 1 sends
 *  whole packets. Drops the rest of a packet still in parts.
 */
void msbc_split_init(uint8_t parts);

/** Whether parts of the last packet are still to be sent. */
bool msbc_split_pending(void);

/** buf ends with a packet just encoded: keep all but its first part for
 *  msbc_split_next(), and leave that part in buf.
 */
void msbc_split_first(struct net_buf *buf);

/** Append the next part of the packet to buf. */
void msbc_split_next(struct net_buf *buf);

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
