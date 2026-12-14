/*
 * SPDX-License-Identifier: Apache-2.0
 */

/* Serial console commands. */

#ifndef MT_TEST_MIC_CMD_H_
#define MT_TEST_MIC_CMD_H_

#include <stdbool.h>
#include <stdint.h>

enum cmd_type {
	CMD_MUTE,
	CMD_UNMUTE,
	/* tone <hz> [amp] */
	CMD_TONE,
	/* gap <ms> */
	CMD_GAP,
	/* gap <ms> at <frame>: the gap starts at that frame of the clip. */
	CMD_GAP_AT,
	CMD_FORGET,
	CMD_STATUS,
	/* play clip | play stop */
	CMD_PLAY,
};

enum cmd_play {
	CMD_PLAY_CLIP,
	CMD_PLAY_STOP,
};

#define CMD_TONE_HZ_MIN 20U
#define CMD_TONE_HZ_MAX 7000U
#define CMD_AMP_MAX     32767U
#define CMD_GAP_MS_MIN  1U
#define CMD_GAP_MS_MAX  60000U

/* amp of a tone command without an amplitude: keep the current one. */
#define CMD_AMP_KEEP (-1)

/* A request tag: "#" and exactly this many hex digits. */
#define CMD_TAG_DIGITS 8U

struct cmd {
	enum cmd_type type;
	uint32_t hz;
	int32_t amp;
	uint32_t ms;
	uint32_t at;
	enum cmd_play play;
	/* "#<CMD_TAG_DIGITS hex digits>" as the last token: a request tag that the
	 * answers repeat, so that the host can tell them from older lines.
	 */
	bool tagged;
	uint32_t tag;
};

/* Parse one line. Returns 0, -EINVAL for an unknown command, a malformed
 * argument or tag, -ERANGE for a number out of range.
 */
int cmd_parse(const char *line, struct cmd *out);

#endif /* MT_TEST_MIC_CMD_H_ */
