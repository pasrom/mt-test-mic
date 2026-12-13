/*
 * SPDX-License-Identifier: Apache-2.0
 */

/* Serial console commands. */

#ifndef MT_TEST_MIC_CMD_H_
#define MT_TEST_MIC_CMD_H_

#include <stdint.h>

enum cmd_type {
	CMD_MUTE,
	CMD_UNMUTE,
	/* tone <hz> [amp] */
	CMD_TONE,
	/* gap <ms> */
	CMD_GAP,
	CMD_FORGET,
	CMD_STATUS,
};

#define CMD_TONE_HZ_MIN 20U
#define CMD_TONE_HZ_MAX 7000U
#define CMD_AMP_MAX     32767U
#define CMD_GAP_MS_MIN  1U
#define CMD_GAP_MS_MAX  60000U

/* amp of a tone command without an amplitude: keep the current one. */
#define CMD_AMP_KEEP (-1)

struct cmd {
	enum cmd_type type;
	uint32_t hz;
	int32_t amp;
	uint32_t ms;
};

/* Parse one line. Returns 0, -EINVAL for an unknown command or a malformed
 * argument, -ERANGE for a number out of range.
 */
int cmd_parse(const char *line, struct cmd *out);

#endif /* MT_TEST_MIC_CMD_H_ */
