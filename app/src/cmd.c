/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdbool.h>
#include <string.h>

#include <zephyr/sys/util.h>

#include "cmd.h"

#define MAX_ARGS  4
#define MAX_TOKEN 16

/* A token of MAX_TOKEN - 1 decimal digits fits in 64 bits. */
BUILD_ASSERT(MAX_TOKEN - 1 <= 19);

static bool is_space(char c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* Split line into tokens and return how many there are. The first MAX_ARGS
 * are stored; one longer than MAX_TOKEN - 1 characters is stored empty, which
 * no command and no number accepts.
 */
static int split(const char *line, char tok[MAX_ARGS][MAX_TOKEN])
{
	int n = 0;

	while (true) {
		size_t len = 0;

		while (is_space(*line)) {
			line++;
		}
		if (*line == '\0') {
			return n;
		}
		for (; *line != '\0' && !is_space(*line); line++, len++) {
			if (n < MAX_ARGS && len < MAX_TOKEN - 1) {
				tok[n][len] = *line;
			}
		}
		if (n < MAX_ARGS) {
			tok[n][(len < MAX_TOKEN) ? len : 0] = '\0';
		}
		n++;
	}
}

/* Decimal digits only: no sign, no prefix, no trailing characters. */
static int parse_uint(const char *s, uint32_t min, uint32_t max, uint32_t *out)
{
	uint64_t v = 0;

	if (*s == '\0') {
		return -EINVAL;
	}

	for (; *s != '\0'; s++) {
		if (*s < '0' || *s > '9') {
			return -EINVAL;
		}
		v = v * 10U + (uint64_t)(*s - '0');
	}

	if (v < min || v > max) {
		return -ERANGE;
	}

	*out = (uint32_t)v;
	return 0;
}

int cmd_parse(const char *line, struct cmd *out)
{
	static const struct {
		const char *name;
		enum cmd_type type;
		int max_args;
	} cmds[] = {
		{"mute", CMD_MUTE, 0},     {"unmute", CMD_UNMUTE, 0}, {"tone", CMD_TONE, 2},
		{"gap", CMD_GAP, 1},       {"forget", CMD_FORGET, 0}, {"status", CMD_STATUS, 0},
	};
	/* Tokens that are not there stay empty: an empty line has an empty
	 * command name, which matches none, and a missing number is an empty
	 * one, which parse_uint() refuses.
	 */
	char tok[MAX_ARGS][MAX_TOKEN] = {0};
	uint32_t amp;
	int argc;
	int err;

	argc = split(line, tok);

	for (size_t i = 0; i < ARRAY_SIZE(cmds); i++) {
		if (strcmp(tok[0], cmds[i].name) != 0) {
			continue;
		}
		if (argc - 1 > cmds[i].max_args) {
			return -EINVAL;
		}

		*out = (struct cmd){.type = cmds[i].type, .amp = CMD_AMP_KEEP};

		switch (cmds[i].type) {
		case CMD_TONE:
			err = parse_uint(tok[1], CMD_TONE_HZ_MIN, CMD_TONE_HZ_MAX, &out->hz);
			if (err == 0 && argc == 3) {
				err = parse_uint(tok[2], 0U, CMD_AMP_MAX, &amp);
				if (err == 0) {
					out->amp = (int32_t)amp;
				}
			}
			return err;
		case CMD_GAP:
			return parse_uint(tok[1], CMD_GAP_MS_MIN, CMD_GAP_MS_MAX, &out->ms);
		default:
			return 0;
		}
	}

	return -EINVAL;
}
