/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdbool.h>
#include <string.h>

#include <zephyr/sys/util.h>

#include "cmd.h"

/* The most arguments a command takes ("gap MS at FRAME"). */
#define MOST_ARGS 3
/* The command, its arguments and a tag. */
#define MAX_ARGS  5
BUILD_ASSERT(MAX_ARGS == MOST_ARGS + 2);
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

/* The digits of a tag after its "#": CMD_TAG_DIGITS hex digits. A fixed
 * length keeps an argument such as "#8000" from passing for a tag.
 */
static int parse_tag(const char *s, uint32_t *out)
{
	uint32_t v = 0U;
	size_t n = 0U;

	for (; *s != '\0'; s++, n++) {
		uint32_t d;

		if (*s >= '0' && *s <= '9') {
			d = (uint32_t)(*s - '0');
		} else if (*s >= 'a' && *s <= 'f') {
			d = (uint32_t)(*s - 'a') + 10U;
		} else if (*s >= 'A' && *s <= 'F') {
			d = (uint32_t)(*s - 'A') + 10U;
		} else {
			return -EINVAL;
		}
		v = (v << 4) | d;
	}
	if (n != CMD_TAG_DIGITS) {
		return -EINVAL;
	}

	*out = v;
	return 0;
}

int cmd_parse(const char *line, struct cmd *out)
{
	static const struct {
		const char *name;
		enum cmd_type type;
		int max_args;
	} cmds[] = {
		{"mute", CMD_MUTE, 0},        {"unmute", CMD_UNMUTE, 0}, {"tone", CMD_TONE, 2},
		{"gap", CMD_GAP, MOST_ARGS}, {"forget", CMD_FORGET, 0}, {"status", CMD_STATUS, 0},
		{"play", CMD_PLAY, 1},
	};
	/* Tokens that are not there stay empty: an empty line has an empty
	 * command name, which matches none, and a missing number is an empty
	 * one, which parse_uint() refuses.
	 */
	char tok[MAX_ARGS][MAX_TOKEN] = {0};
	uint32_t amp;
	uint32_t tag = 0U;
	bool tagged = false;
	int argc;
	int err;

	argc = split(line, tok);
	/* The tag is left in tok[]: it is past the arguments that count, and
	 * no command and no number takes a token that starts with "#".
	 */
	if (argc > 0 && argc <= MAX_ARGS && tok[argc - 1][0] == '#') {
		err = parse_tag(&tok[argc - 1][1], &tag);
		if (err != 0) {
			return err;
		}
		tagged = true;
		argc--;
	}

	for (size_t i = 0; i < ARRAY_SIZE(cmds); i++) {
		if (strcmp(tok[0], cmds[i].name) != 0) {
			continue;
		}
		if (argc - 1 > cmds[i].max_args) {
			return -EINVAL;
		}

		*out = (struct cmd){
			.type = cmds[i].type, .amp = CMD_AMP_KEEP, .tagged = tagged, .tag = tag};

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
			err = parse_uint(tok[1], CMD_GAP_MS_MIN, CMD_GAP_MS_MAX, &out->ms);
			if (err == 0 && argc > 2) {
				/* "gap MS at" is refused as a missing number. */
				if (strcmp(tok[2], "at") != 0) {
					return -EINVAL;
				}
				out->type = CMD_GAP_AT;
				err = parse_uint(tok[3], 0U, UINT32_MAX, &out->at);
			}
			return err;
		case CMD_PLAY:
			if (strcmp(tok[1], "clip") == 0) {
				out->play = CMD_PLAY_CLIP;
			} else if (strcmp(tok[1], "stop") == 0) {
				out->play = CMD_PLAY_STOP;
			} else {
				return -EINVAL;
			}
			return 0;
		default:
			return 0;
		}
	}

	return -EINVAL;
}
