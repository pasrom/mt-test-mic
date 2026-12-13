/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <zephyr/sys/byteorder.h>

#include "clip_fmt.h"

int clip_hdr_parse(const uint8_t hdr[CLIP_HDR_LEN], uint32_t area_size, struct clip_info *out)
{
	uint32_t frames;

	if (memcmp(hdr, "MTCL", 4) != 0) {
		return -ENOENT;
	}
	if (hdr[4] != CLIP_VERSION || hdr[5] != CLIP_FRAME_LEN) {
		return -EINVAL;
	}

	frames = sys_get_le32(&hdr[8]);
	if (area_size < CLIP_HDR_LEN ||
	    (uint64_t)frames * CLIP_FRAME_LEN > (uint64_t)(area_size - CLIP_HDR_LEN)) {
		return -EFBIG;
	}

	out->frames = frames;
	out->crc32 = sys_get_le32(&hdr[12]);
	memcpy(out->sha256, &hdr[16], CLIP_SHA256_LEN);
	return 0;
}

uint32_t clip_frame_offset(uint32_t pos)
{
	return CLIP_HDR_LEN + pos * CLIP_FRAME_LEN;
}
