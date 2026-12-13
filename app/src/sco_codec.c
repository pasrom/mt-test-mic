/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>

#include "sco_codec.h"

const char *sco_codec_of(uint8_t air_mode, uint8_t codec_id)
{
	if (air_mode == SCO_AIR_CVSD) {
		return "cvsd";
	}
	if (air_mode != SCO_AIR_TRANSPARENT) {
		return "other";
	}
	if (codec_id == SCO_CODEC_MSBC) {
		return "msbc";
	}
	if (codec_id == SCO_CODEC_LC3_SWB) {
		return "lc3-swb";
	}
	return "other";
}

bool sco_codec_allows_clip(const char *codec)
{
	return strcmp(codec, "down") == 0 || strcmp(codec, "msbc") == 0;
}

const char *sco_codec_after_init(const char *codec, int err)
{
	if (err != 0 && (strcmp(codec, "msbc") == 0 || strcmp(codec, "cvsd") == 0)) {
		return "error";
	}
	return codec;
}
