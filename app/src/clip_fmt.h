/*
 * SPDX-License-Identifier: Apache-2.0
 */

/* Layout of the audio clip in its flash partition, little endian:
 *
 *    0  "MTCL"
 *    4  u8  version (1)
 *    5  u8  frame length (57: mSBC frames without the H2 header and pad)
 *    6  u16 reserved, 0
 *    8  u32 number of frames
 *   12  u32 CRC-32 (IEEE) of the frames
 *   16  32 bytes SHA-256 of the frames, computed by the host
 *   48  16 bytes reserved, 0
 *   64  the frames, one after the other
 *
 * The firmware checks the CRC; the SHA-256 identifies the clip, so that the
 * host writes it only when it differs.
 */

#ifndef MT_TEST_MIC_CLIP_FMT_H_
#define MT_TEST_MIC_CLIP_FMT_H_

#include <stdint.h>

#define CLIP_HDR_LEN     64U
#define CLIP_VERSION     1U
#define CLIP_FRAME_LEN   57U
#define CLIP_SHA256_LEN  32U

struct clip_info {
	uint32_t frames;
	uint32_t crc32;
	uint8_t sha256[CLIP_SHA256_LEN];
};

/* Parse the header of a partition of area_size bytes. Returns 0, -ENOENT
 * when there is no clip (wrong magic, e.g. erased flash), -EINVAL for an
 * unknown version or frame length, -EFBIG when the frames do not fit.
 */
int clip_hdr_parse(const uint8_t hdr[CLIP_HDR_LEN], uint32_t area_size, struct clip_info *out);

/* Offset of frame pos in the partition. */
uint32_t clip_frame_offset(uint32_t pos);

#endif /* MT_TEST_MIC_CLIP_FMT_H_ */
