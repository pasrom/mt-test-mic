/*
 * SPDX-License-Identifier: Apache-2.0
 */

/* What an audio (SCO) link carries, and whether the clip can be sent over it.
 * Without Bluetooth headers, for the unit tests; main.c checks that the
 * values match the Zephyr ones.
 */

#ifndef MT_TEST_MIC_SCO_CODEC_H_
#define MT_TEST_MIC_SCO_CODEC_H_

#include <stdbool.h>
#include <stdint.h>

/* HCI air modes (coding formats). */
#define SCO_AIR_CVSD        0x02U
#define SCO_AIR_TRANSPARENT 0x03U
/* HFP codec IDs. */
#define SCO_CODEC_MSBC    0x02U
#define SCO_CODEC_LC3_SWB 0x03U

/* "cvsd", "msbc", "lc3-swb" or "other", the same decision as voice_init():
 * CVSD by the air mode, otherwise the negotiated codec on a transparent link.
 */
const char *sco_codec_of(uint8_t air_mode, uint8_t codec_id);
/* What a link carries after a step of the voice path (voice_init(),
 * codec_init(), the starts) returned err: "error" for an mSBC or CVSD link
 * it failed on, which then carries neither tone nor clip (once voice_init()
 * succeeded, the TX thread may still send silence, so tx and fill can
 * grow); otherwise the name as it is.
 */
const char *sco_codec_after_init(const char *codec, int err);
/* Whether "play clip" may start with a link in this state ("down" or one of
 * the names above): with no link yet, or on mSBC.
 */
bool sco_codec_allows_clip(const char *codec);

#endif /* MT_TEST_MIC_SCO_CODEC_H_ */
