/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>

#include <zephyr/ztest.h>

#include "cmd.h"

ZTEST_SUITE(cmd, NULL, NULL, NULL, NULL, NULL);

static struct cmd parse_ok(const char *line)
{
	struct cmd c;

	zassert_ok(cmd_parse(line, &c), "\"%s\" refused", line);
	return c;
}

static void parse_err(const char *line, int err)
{
	struct cmd c;

	zassert_equal(cmd_parse(line, &c), err, "\"%s\" not answered with %d", line, err);
}

ZTEST(cmd, test_plain_commands)
{
	zassert_equal(parse_ok("mute").type, CMD_MUTE);
	zassert_equal(parse_ok("unmute").type, CMD_UNMUTE);
	zassert_equal(parse_ok("forget").type, CMD_FORGET);
	zassert_equal(parse_ok("status").type, CMD_STATUS);
	/* Surrounding blanks and the line end of a terminal. */
	zassert_equal(parse_ok("  mute \r\n").type, CMD_MUTE);
}

ZTEST(cmd, test_tone)
{
	struct cmd c = parse_ok("tone 440");

	zassert_equal(c.type, CMD_TONE);
	zassert_equal(c.hz, 440);
	zassert_equal(c.amp, CMD_AMP_KEEP);

	c = parse_ok("tone\t1000   8000");
	zassert_equal(c.hz, 1000);
	zassert_equal(c.amp, 8000);

	c = parse_ok("tone 1000 0");
	zassert_equal(c.amp, 0);
}

ZTEST(cmd, test_tone_ranges)
{
	zassert_equal(parse_ok("tone 20").hz, CMD_TONE_HZ_MIN);
	zassert_equal(parse_ok("tone 7000").hz, CMD_TONE_HZ_MAX);
	zassert_equal(parse_ok("tone 1000 32767").amp, CMD_AMP_MAX);
	parse_err("tone 19", -ERANGE);
	parse_err("tone 7001", -ERANGE);
	parse_err("tone 0", -ERANGE);
	parse_err("tone 1000 32768", -ERANGE);
	parse_err("tone 4294967296", -ERANGE);
	parse_err("tone 999999999999999", -ERANGE);
}

ZTEST(cmd, test_gap)
{
	struct cmd c = parse_ok("gap 500");

	zassert_equal(c.type, CMD_GAP);
	zassert_equal(c.ms, 500);
	zassert_equal(parse_ok("gap 1").ms, CMD_GAP_MS_MIN);
	zassert_equal(parse_ok("gap 60000").ms, CMD_GAP_MS_MAX);
	parse_err("gap 0", -ERANGE);
	parse_err("gap 60001", -ERANGE);
}

ZTEST(cmd, test_gap_at)
{
	struct cmd c = parse_ok("gap 500 at 1200");

	zassert_equal(c.type, CMD_GAP_AT);
	zassert_equal(c.ms, 500);
	zassert_equal(c.at, 1200);
	zassert_equal(parse_ok("gap 1 at 0").at, 0U);
	zassert_equal(parse_ok("gap 1 at 4294967295").at, UINT32_MAX);
	c = parse_ok("gap 500 at 1200 #0000002a");
	zassert_equal(c.type, CMD_GAP_AT);
	zassert_equal(c.at, 1200);
	zassert_true(c.tagged);
	parse_err("gap 500 at", -EINVAL);
	parse_err("gap 500 to 1200", -EINVAL);
	parse_err("gap 500 at x", -EINVAL);
	parse_err("gap 500 at 1200 1", -EINVAL);
	parse_err("gap 0 at 1200", -ERANGE);
	parse_err("gap 500 at 4294967296", -ERANGE);
	parse_err("tone 1000 at 5", -EINVAL);
}

ZTEST(cmd, test_invalid)
{
	parse_err("", -EINVAL);
	parse_err("   ", -EINVAL);
	parse_err("Mute", -EINVAL);
	parse_err("mutex", -EINVAL);
	parse_err("mute now", -EINVAL);
	parse_err("forget 1", -EINVAL);
	parse_err("tone", -EINVAL);
	parse_err("tone abc", -EINVAL);
	parse_err("tone -5", -EINVAL);
	parse_err("tone +5", -EINVAL);
	parse_err("tone 0x100", -EINVAL);
	parse_err("tone 100Hz", -EINVAL);
	parse_err("tone 1000 8000 1", -EINVAL);
	parse_err("tone 1000 x", -EINVAL);
	parse_err("gap", -EINVAL);
	parse_err("gap 1 2", -EINVAL);
	parse_err("a b c d e f", -EINVAL);
	parse_err("tone 0000000000000001000", -EINVAL);
}

ZTEST(cmd, test_token_length)
{
	/* 15 characters is the longest token, one more makes it invalid. */
	zassert_equal(parse_ok("tone 000000000001000").hz, 1000);
	parse_err("tone 0000000000001000", -EINVAL);
	parse_err("tone 1000 000000000000001000", -EINVAL);
	parse_err("mutemutemutemute", -EINVAL);
	/* The last token stored, far too long. */
	parse_err("tone 1000 8000 000000000000000000000000000000000000000", -EINVAL);
}

ZTEST(cmd, test_missing_argument_after_full_line)
{
	struct cmd c;

	/* Nothing of the line before may stand in for the missing argument:
	 * both calls from here, so that they get the same stack.
	 */
	zassert_ok(cmd_parse("tone 440 100", &c));
	zassert_equal(cmd_parse("tone", &c), -EINVAL);
	zassert_ok(cmd_parse("gap 500", &c));
	zassert_equal(cmd_parse("gap", &c), -EINVAL);
	zassert_ok(cmd_parse("gap 500 at 7", &c));
	zassert_ok(cmd_parse("gap 500", &c));
	zassert_equal(c.type, CMD_GAP);
	zassert_equal(cmd_parse("gap 500 at", &c), -EINVAL);
	zassert_ok(cmd_parse("mute", &c));
	zassert_equal(cmd_parse("", &c), -EINVAL);
}

ZTEST(cmd, test_many_tokens)
{
	/* More tokens than are stored: still counted, still refused. */
	parse_err("tone 1000 8000 1 2 3 4 5 6 7 8", -EINVAL);
	parse_err("mute 1 2 3 4 5 6", -EINVAL);
}

ZTEST(cmd, test_tag)
{
	struct cmd c;

	zassert_ok(cmd_parse("status", &c));
	zassert_false(c.tagged);

	zassert_ok(cmd_parse("status #00001a2B", &c));
	zassert_equal(c.type, CMD_STATUS);
	zassert_true(c.tagged);
	zassert_equal(c.tag, 0x1a2bU);

	zassert_ok(cmd_parse("forget #ffffffff", &c));
	zassert_equal(c.type, CMD_FORGET);
	zassert_equal(c.tag, 0xffffffffU);

	zassert_ok(cmd_parse("tone 440 8000 #00000000", &c));
	zassert_equal(c.hz, 440U);
	zassert_equal(c.amp, 8000);
	zassert_true(c.tagged);
	zassert_equal(c.tag, 0U);

	/* The tag does not count as an argument, and is not one. */
	zassert_ok(cmd_parse("gap 5 #0000000a", &c));
	zassert_equal(c.ms, 5U);
	zassert_equal(cmd_parse("tone #0000000a", &c), -EINVAL);
}

ZTEST(cmd, test_bad_tag)
{
	struct cmd c;

	zassert_equal(cmd_parse("status #", &c), -EINVAL);
	zassert_equal(cmd_parse("status #123456789", &c), -EINVAL);
	zassert_equal(cmd_parse("status #12g4", &c), -EINVAL);
	zassert_equal(cmd_parse("status #0000012g", &c), -EINVAL);
	/* Shorter than a tag: an argument, which these commands refuse. */
	zassert_equal(cmd_parse("status #1a2b", &c), -EINVAL);
	zassert_equal(cmd_parse("status #1234567", &c), -EINVAL);
	zassert_equal(cmd_parse("tone 440 #8000", &c), -EINVAL);
	zassert_equal(cmd_parse("status #0000001G", &c), -EINVAL);
	zassert_equal(cmd_parse("status #00000001 x", &c), -EINVAL);
	zassert_equal(cmd_parse("#00000001", &c), -EINVAL);
	zassert_equal(cmd_parse("mute #00000001 #00000002", &c), -EINVAL);
}

ZTEST(cmd, test_play)
{
	struct cmd c = parse_ok("play clip");

	zassert_equal(c.type, CMD_PLAY);
	zassert_equal(c.play, CMD_PLAY_CLIP);
	zassert_equal(parse_ok(" play  stop\r\n").play, CMD_PLAY_STOP);
	parse_err("play", -EINVAL);
	parse_err("play tone", -EINVAL);
	parse_err("play clip now", -EINVAL);
	parse_err("play CLIP", -EINVAL);
}
