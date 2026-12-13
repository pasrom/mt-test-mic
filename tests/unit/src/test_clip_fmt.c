/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <zephyr/sys/byteorder.h>
#include <zephyr/ztest.h>

#include "clip_fmt.h"

ZTEST_SUITE(clip_fmt, NULL, NULL, NULL, NULL, NULL);

static uint8_t hdr[CLIP_HDR_LEN];

static void make(uint32_t frames)
{
	memset(hdr, 0, sizeof(hdr));
	memcpy(hdr, "MTCL", 4);
	hdr[4] = CLIP_VERSION;
	hdr[5] = CLIP_FRAME_LEN;
	sys_put_le32(frames, &hdr[8]);
	sys_put_le32(0xdeadbeefU, &hdr[12]);
	for (int i = 0; i < CLIP_SHA256_LEN; i++) {
		hdr[16 + i] = (uint8_t)i;
	}
}

ZTEST(clip_fmt, test_valid)
{
	struct clip_info info;

	make(6635);
	zassert_ok(clip_hdr_parse(hdr, 0x230000, &info));
	zassert_equal(info.frames, 6635U);
	zassert_equal(info.crc32, 0xdeadbeefU);
	zassert_equal(info.sha256[0], 0);
	zassert_equal(info.sha256[31], 31);
}

ZTEST(clip_fmt, test_erased_flash_is_no_clip)
{
	struct clip_info info;

	memset(hdr, 0xff, sizeof(hdr));
	zassert_equal(clip_hdr_parse(hdr, 0x230000, &info), -ENOENT);
}

ZTEST(clip_fmt, test_every_magic_byte_counts)
{
	struct clip_info info;

	for (int i = 0; i < 4; i++) {
		make(1);
		hdr[i] ^= 0x20;
		zassert_equal(clip_hdr_parse(hdr, 0x230000, &info), -ENOENT, "byte %d", i);
	}
}

ZTEST(clip_fmt, test_unknown_version_or_frame_length)
{
	struct clip_info info;

	make(1);
	hdr[4] = CLIP_VERSION + 1U;
	zassert_equal(clip_hdr_parse(hdr, 0x230000, &info), -EINVAL);
	make(1);
	hdr[5] = 60U;
	zassert_equal(clip_hdr_parse(hdr, 0x230000, &info), -EINVAL);
}

ZTEST(clip_fmt, test_size_limit)
{
	struct clip_info info;
	uint32_t area = CLIP_HDR_LEN + 10U * CLIP_FRAME_LEN;

	make(10);
	zassert_ok(clip_hdr_parse(hdr, area, &info), "exactly full");
	make(11);
	zassert_equal(clip_hdr_parse(hdr, area, &info), -EFBIG);
	/* frames * 57 is 2^32 + 32: in 32 bits it would look like 32 bytes. */
	make(75350304U);
	zassert_equal(clip_hdr_parse(hdr, 0x230000, &info), -EFBIG);
	make(0);
	zassert_equal(clip_hdr_parse(hdr, CLIP_HDR_LEN - 1U, &info), -EFBIG);
}

ZTEST(clip_fmt, test_frame_offset)
{
	zassert_equal(clip_frame_offset(0U), CLIP_HDR_LEN);
	zassert_equal(clip_frame_offset(1U), CLIP_HDR_LEN + CLIP_FRAME_LEN);
	zassert_equal(clip_frame_offset(40240U), CLIP_HDR_LEN + 40240U * CLIP_FRAME_LEN);
}
