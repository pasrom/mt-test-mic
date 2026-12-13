/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>

#include <zephyr/ztest.h>

#include "sco_codec.h"

ZTEST_SUITE(sco_codec, NULL, NULL, NULL, NULL, NULL);

ZTEST(sco_codec, test_cvsd_by_air_mode)
{
	/* Whatever was negotiated before: the air mode decides. */
	zassert_str_equal(sco_codec_of(SCO_AIR_CVSD, SCO_CODEC_MSBC), "cvsd");
	zassert_str_equal(sco_codec_of(SCO_AIR_CVSD, SCO_CODEC_LC3_SWB), "cvsd");
	zassert_str_equal(sco_codec_of(SCO_AIR_CVSD, 0x01U), "cvsd");
}

ZTEST(sco_codec, test_transparent_by_codec)
{
	zassert_str_equal(sco_codec_of(SCO_AIR_TRANSPARENT, SCO_CODEC_MSBC), "msbc");
	zassert_str_equal(sco_codec_of(SCO_AIR_TRANSPARENT, SCO_CODEC_LC3_SWB), "lc3-swb");
	zassert_str_equal(sco_codec_of(SCO_AIR_TRANSPARENT, 0x01U), "other");
}

ZTEST(sco_codec, test_other_air_modes)
{
	zassert_str_equal(sco_codec_of(0x00U, SCO_CODEC_MSBC), "other");
	zassert_str_equal(sco_codec_of(0x01U, SCO_CODEC_MSBC), "other");
	zassert_str_equal(sco_codec_of(0x04U, SCO_CODEC_MSBC), "other");
	zassert_str_equal(sco_codec_of(0xffU, SCO_CODEC_MSBC), "other");
}

ZTEST(sco_codec, test_unknown_codec)
{
	zassert_str_equal(sco_codec_of(SCO_AIR_TRANSPARENT, 0x04U), "other");
	zassert_str_equal(sco_codec_of(SCO_AIR_TRANSPARENT, 0x00U), "other");
}

ZTEST(sco_codec, test_after_init)
{
	zassert_str_equal(sco_codec_after_init("msbc", 0), "msbc");
	zassert_str_equal(sco_codec_after_init("cvsd", 0), "cvsd");
	zassert_str_equal(sco_codec_after_init("msbc", -EINVAL), "error");
	zassert_str_equal(sco_codec_after_init("cvsd", -EIO), "error");
	/* The voice path refuses these anyway; their name says more. */
	zassert_str_equal(sco_codec_after_init("lc3-swb", -EINVAL), "lc3-swb");
	zassert_str_equal(sco_codec_after_init("other", -EINVAL), "other");
}

ZTEST(sco_codec, test_clip_gate)
{
	zassert_true(sco_codec_allows_clip("down"));
	zassert_true(sco_codec_allows_clip("msbc"));
	zassert_false(sco_codec_allows_clip("cvsd"));
	zassert_false(sco_codec_allows_clip("lc3-swb"));
	zassert_false(sco_codec_allows_clip("other"));
	zassert_false(sco_codec_allows_clip("error"));
}
