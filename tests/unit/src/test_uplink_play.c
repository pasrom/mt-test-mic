/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <zephyr/ztest.h>

#include "uplink_play.h"

#define CAP 8U

static uint8_t mem[CAP][FRAME_RING_FRAME_LEN];
static struct frame_ring ring;
static struct uplink_play play;
static uint8_t chunk[CAP][FRAME_RING_FRAME_LEN];

static void before(void *f)
{
	ARG_UNUSED(f);
	memset(mem, 0, sizeof(mem));
	frame_ring_init(&ring, mem, CAP);
	uplink_play_init(&play, &ring);
	for (uint32_t i = 0; i < CAP; i++) {
		memset(chunk[i], (int)(0x10U + i), FRAME_RING_FRAME_LEN);
	}
}

ZTEST_SUITE(uplink_play, NULL, NULL, before, NULL, NULL);

/* Plan a refill of at most max frames and complete it with chunk. */
static struct uplink_refill refill(uint32_t max)
{
	struct uplink_refill r = uplink_play_refill_plan(&play, max);

	zassert_true(uplink_play_refill_done(&play, r, chunk));
	return r;
}

ZTEST(uplink_play, test_tone_without_a_play)
{
	uint8_t f[FRAME_RING_FRAME_LEN];
	bool want = true;

	zassert_equal(uplink_play_next(&play, f, false, &want), UPLINK_SRC_TONE);
	zassert_false(want);
	zassert_equal(uplink_play_refill_plan(&play, 4U).n, 0U);
	zassert_str_equal(uplink_play_state_name(play.state), "tone");
}

ZTEST(uplink_play, test_plan_is_bounded_by_max_space_and_clip)
{
	uplink_play_start(&play, 5U);
	zassert_equal(uplink_play_refill_plan(&play, 3U).n, 3U);
	(void)refill(3U);
	zassert_equal(play.read_pos, 3U);
	/* 2 frames of the clip left, 5 places in the ring. */
	zassert_equal(uplink_play_refill_plan(&play, 4U).n, 2U);
	(void)refill(4U);
	zassert_equal(play.read_pos, 5U);
	zassert_equal(uplink_play_refill_plan(&play, 4U).n, 0U);
}

ZTEST(uplink_play, test_plan_is_bounded_by_ring_space)
{
	uplink_play_start(&play, 100U);
	(void)refill(CAP - 2U);
	zassert_equal(uplink_play_refill_plan(&play, CAP).n, 2U);
}

ZTEST(uplink_play, test_frames_in_order_then_end)
{
	uint8_t f[FRAME_RING_FRAME_LEN];
	bool want;
	struct uplink_refill r;

	uplink_play_start(&play, 2U);
	r = refill(4U);
	zassert_equal(r.pos, 0U);
	zassert_equal(r.n, 2U);

	zassert_equal(uplink_play_next(&play, f, false, &want), UPLINK_SRC_FRAME);
	zassert_equal(f[0], 0x10);
	/* Counted once sent, not when handed out. */
	zassert_equal(play.sent, 0U);
	uplink_play_sent(&play, play.generation);
	zassert_equal(uplink_play_next(&play, f, false, &want), UPLINK_SRC_FRAME);
	zassert_equal(f[0], 0x11);
	uplink_play_sent(&play, play.generation);
	zassert_equal(play.sent, 2U);

	/* All read and sent: the end, not an underrun. */
	zassert_equal(uplink_play_next(&play, f, false, &want), UPLINK_SRC_SILENCE);
	zassert_false(want);
	zassert_equal(play.state, UPLINK_PLAY_END);
	zassert_equal(play.underruns, 0U);
	zassert_equal(uplink_play_next(&play, f, false, &want), UPLINK_SRC_SILENCE);
	zassert_equal(play.underruns, 0U);
	zassert_str_equal(uplink_play_state_name(play.state), "end");
}

ZTEST(uplink_play, test_underrun_counts_and_asks_for_a_refill)
{
	uint8_t f[FRAME_RING_FRAME_LEN];
	bool want = false;

	uplink_play_start(&play, 10U);
	zassert_equal(uplink_play_next(&play, f, false, &want), UPLINK_SRC_SILENCE);
	zassert_true(want);
	zassert_equal(play.underruns, 1U);
	zassert_equal(play.state, UPLINK_PLAY_CLIP);
}

ZTEST(uplink_play, test_refill_asked_below_half)
{
	uint8_t f[FRAME_RING_FRAME_LEN];
	bool want = true;

	uplink_play_start(&play, 100U);
	(void)refill(CAP);
	/* 8 in the ring: after one, 7 are left, not below half. */
	zassert_equal(uplink_play_next(&play, f, false, &want), UPLINK_SRC_FRAME);
	zassert_false(want);
	for (int i = 0; i < 3; i++) {
		(void)uplink_play_next(&play, f, false, &want);
	}
	/* 4 left: half, not below. */
	zassert_false(want);
	(void)uplink_play_next(&play, f, false, &want);
	/* 3 left. */
	zassert_true(want);
}

ZTEST(uplink_play, test_refill_of_an_earlier_play_is_dropped)
{
	struct uplink_refill r;

	uplink_play_start(&play, 10U);
	r = uplink_play_refill_plan(&play, 4U);
	uplink_play_start(&play, 10U);
	zassert_false(uplink_play_refill_done(&play, r, chunk));
	zassert_equal(frame_ring_count(&ring), 0U);
	zassert_equal(play.read_pos, 0U);

	r = uplink_play_refill_plan(&play, 4U);
	uplink_play_stop(&play);
	zassert_false(uplink_play_refill_done(&play, r, chunk));
	zassert_equal(frame_ring_count(&ring), 0U);
}

ZTEST(uplink_play, test_start_resets_counts_and_ring)
{
	uint8_t f[FRAME_RING_FRAME_LEN];
	bool want;

	uplink_play_start(&play, 10U);
	(void)refill(2U);
	(void)uplink_play_next(&play, f, false, &want);
	uplink_play_sent(&play, play.generation);
	(void)uplink_play_next(&play, f, false, &want);
	uplink_play_sent(&play, play.generation);
	(void)uplink_play_next(&play, f, false, &want);
	zassert_equal(play.sent, 2U);
	zassert_equal(play.underruns, 1U);

	(void)refill(2U);
	zassert_equal(frame_ring_count(&ring), 2U);

	uplink_play_start(&play, 3U);
	zassert_equal(play.sent, 0U);
	zassert_equal(play.underruns, 0U);
	zassert_equal(play.read_pos, 0U);
	zassert_equal(play.frames, 3U);
	zassert_equal(frame_ring_count(&ring), 0U);
}

ZTEST(uplink_play, test_stop_goes_back_to_the_tone)
{
	uint8_t f[FRAME_RING_FRAME_LEN];
	bool want;

	uplink_play_start(&play, 10U);
	(void)refill(4U);
	uplink_play_stop(&play);
	zassert_equal(frame_ring_count(&ring), 0U);
	zassert_equal(uplink_play_next(&play, f, false, &want), UPLINK_SRC_TONE);
}

ZTEST(uplink_play, test_failed_read_latches_an_error)
{
	uint8_t f[FRAME_RING_FRAME_LEN];
	bool want = true;
	struct uplink_refill r;

	uplink_play_start(&play, 10U);
	r = uplink_play_refill_plan(&play, 4U);
	zassert_true(uplink_play_refill_failed(&play, r));
	zassert_equal(play.state, UPLINK_PLAY_ERROR);
	zassert_str_equal(uplink_play_state_name(play.state), "error");
	/* Silence, no refill and no underrun from now on. */
	zassert_equal(uplink_play_next(&play, f, false, &want), UPLINK_SRC_SILENCE);
	zassert_false(want);
	zassert_equal(play.underruns, 0U);
	zassert_equal(uplink_play_refill_plan(&play, 4U).n, 0U);

	/* A new play starts over. */
	uplink_play_start(&play, 10U);
	zassert_equal(play.state, UPLINK_PLAY_CLIP);
}

ZTEST(uplink_play, test_failed_read_of_an_earlier_play_is_ignored)
{
	struct uplink_refill r;

	uplink_play_start(&play, 10U);
	r = uplink_play_refill_plan(&play, 4U);
	uplink_play_start(&play, 10U);
	zassert_false(uplink_play_refill_failed(&play, r));
	zassert_equal(play.state, UPLINK_PLAY_CLIP);
}

ZTEST(uplink_play, test_state_names)
{
	zassert_str_equal(uplink_play_state_name(UPLINK_PLAY_CLIP), "clip");
	zassert_str_equal(uplink_play_state_name((enum uplink_play_state)7), "?");
}

ZTEST(uplink_play, test_failed_read_drops_the_ring)
{
	uint8_t f[FRAME_RING_FRAME_LEN];
	bool want = true;
	struct uplink_refill r;

	uplink_play_start(&play, 100U);
	(void)refill(4U);
	r = uplink_play_refill_plan(&play, 4U);
	zassert_true(uplink_play_refill_failed(&play, r));
	/* The frames read before the failure are not sent after it. */
	zassert_equal(frame_ring_count(&ring), 0U);
	zassert_equal(uplink_play_next(&play, f, false, &want), UPLINK_SRC_SILENCE);
	zassert_false(want);
	zassert_equal(play.underruns, 0U);
}

ZTEST(uplink_play, test_error_hands_out_nothing)
{
	uint8_t f[FRAME_RING_FRAME_LEN];
	bool want = true;

	uplink_play_start(&play, 100U);
	(void)refill(4U);
	/* As if a frame got into the ring after the failure. */
	play.state = UPLINK_PLAY_ERROR;
	zassert_equal(uplink_play_next(&play, f, false, &want), UPLINK_SRC_SILENCE);
	zassert_false(want);
	zassert_equal(frame_ring_count(&ring), 4U);
}

ZTEST(uplink_play, test_hold_keeps_the_position)
{
	uint8_t f[FRAME_RING_FRAME_LEN];
	bool want = true;

	uplink_play_start(&play, 100U);
	(void)refill(4U);
	(void)uplink_play_next(&play, f, false, &want);
	zassert_equal(f[0], 0x10);

	/* Muted or in a gap: silence, nothing taken, no underrun, no refill. */
	for (int i = 0; i < 10; i++) {
		zassert_equal(uplink_play_next(&play, f, true, &want), UPLINK_SRC_SILENCE);
		zassert_false(want);
	}
	zassert_equal(frame_ring_count(&ring), 3U);
	zassert_equal(play.underruns, 0U);
	zassert_equal(play.state, UPLINK_PLAY_CLIP);

	/* Then on with the next frame. */
	zassert_equal(uplink_play_next(&play, f, false, &want), UPLINK_SRC_FRAME);
	zassert_equal(f[0], 0x11);
}

ZTEST(uplink_play, test_hold_does_not_end_the_clip)
{
	uint8_t f[FRAME_RING_FRAME_LEN];
	bool want;

	uplink_play_start(&play, 1U);
	(void)refill(4U);
	(void)uplink_play_next(&play, f, false, &want);
	(void)uplink_play_next(&play, f, true, &want);
	zassert_equal(play.state, UPLINK_PLAY_CLIP);
	(void)uplink_play_next(&play, f, false, &want);
	zassert_equal(play.state, UPLINK_PLAY_END);
}

ZTEST(uplink_play, test_hold_leaves_the_tone)
{
	uint8_t f[FRAME_RING_FRAME_LEN];
	bool want;

	/* The tone path mutes itself. */
	zassert_equal(uplink_play_next(&play, f, true, &want), UPLINK_SRC_TONE);
}

ZTEST(uplink_play, test_sent_of_an_earlier_play)
{
	uint8_t f[FRAME_RING_FRAME_LEN];
	bool want;
	uint32_t gen;

	uplink_play_start(&play, 100U);
	(void)refill(4U);
	(void)uplink_play_next(&play, f, false, &want);
	gen = play.generation;
	/* Restarted before the send of that frame was reported. */
	uplink_play_start(&play, 100U);
	uplink_play_sent(&play, gen);
	zassert_equal(play.sent, 0U);
	uplink_play_sent(&play, play.generation);
	zassert_equal(play.sent, 1U);
}

/* Hand out one interval and return its source. */
static enum uplink_src next(void)
{
	uint8_t f[FRAME_RING_FRAME_LEN];
	bool want;

	return uplink_play_next(&play, f, false, &want);
}

ZTEST(uplink_play, test_gap_frames_round_up)
{
	zassert_equal(UPLINK_GAP_FRAMES(1U), 1U);
	zassert_equal(UPLINK_GAP_FRAMES(7U), 1U);
	zassert_equal(UPLINK_GAP_FRAMES(8U), 2U);
	zassert_equal(UPLINK_GAP_FRAMES(15U), 2U);
	zassert_equal(UPLINK_GAP_FRAMES(16U), 3U);
	zassert_equal(UPLINK_GAP_FRAMES(60000U), 8000U);
}

ZTEST(uplink_play, test_gap_at_replaces_from_that_frame)
{
	uint8_t f[FRAME_RING_FRAME_LEN];
	bool want;

	uplink_play_start(&play, 100U);
	(void)refill(CAP);
	zassert_ok(uplink_play_gap_at(&play, 2U, 15U));
	zassert_equal(play.gap, UPLINK_GAP_ARMED);
	zassert_equal(play.gap_at, 2U);
	zassert_equal(next(), UPLINK_SRC_FRAME);
	zassert_equal(next(), UPLINK_SRC_FRAME);
	zassert_equal(play.played, 2U);
	zassert_equal(play.gap, UPLINK_GAP_ARMED);
	/* 15 ms: two intervals of silence in place of frame 2 on. */
	zassert_equal(next(), UPLINK_SRC_SILENCE);
	zassert_equal(play.gap, UPLINK_GAP_HELD);
	zassert_equal(next(), UPLINK_SRC_SILENCE);
	zassert_equal(play.gap, UPLINK_GAP_DONE);
	zassert_equal(play.played, 2U);
	zassert_equal(play.underruns, 0U);
	/* Then on with frame 2, and the frame stays readable. */
	zassert_equal(uplink_play_next(&play, f, false, &want), UPLINK_SRC_FRAME);
	zassert_equal(f[0], 0x12);
	zassert_equal(play.played, 3U);
	zassert_equal(play.gap_at, 2U);
}

ZTEST(uplink_play, test_gap_at_the_next_frame_starts_at_once)
{
	uplink_play_start(&play, 100U);
	(void)refill(CAP);
	zassert_equal(next(), UPLINK_SRC_FRAME);
	zassert_ok(uplink_play_gap_at(&play, 1U, 1U));
	zassert_equal(next(), UPLINK_SRC_SILENCE);
	zassert_equal(play.gap, UPLINK_GAP_DONE);
	zassert_equal(next(), UPLINK_SRC_FRAME);
}

ZTEST(uplink_play, test_gap_at_waits_for_the_console_hold)
{
	uint8_t f[FRAME_RING_FRAME_LEN];
	bool want;

	uplink_play_start(&play, 100U);
	(void)refill(CAP);
	zassert_ok(uplink_play_gap_at(&play, 0U, 8U));
	/* Muted at that frame: the gap starts only when the clip goes on, and
	 * does not count down while the console holds the uplink.
	 */
	zassert_equal(uplink_play_next(&play, f, true, &want), UPLINK_SRC_SILENCE);
	zassert_equal(play.gap, UPLINK_GAP_ARMED);
	zassert_equal(next(), UPLINK_SRC_SILENCE);
	zassert_equal(play.gap, UPLINK_GAP_HELD);
	zassert_equal(uplink_play_next(&play, f, true, &want), UPLINK_SRC_SILENCE);
	zassert_equal(play.gap, UPLINK_GAP_HELD);
	zassert_equal(next(), UPLINK_SRC_SILENCE);
	zassert_equal(play.gap, UPLINK_GAP_DONE);
	zassert_equal(next(), UPLINK_SRC_FRAME);
	zassert_equal(play.played, 1U);
}

ZTEST(uplink_play, test_gap_at_waits_for_an_underrun)
{
	uplink_play_start(&play, 100U);
	(void)refill(1U);
	zassert_ok(uplink_play_gap_at(&play, 2U, 1U));
	zassert_equal(next(), UPLINK_SRC_FRAME);
	/* Frame 1 is late: an underrun, and the gap still waits for frame 2. */
	zassert_equal(next(), UPLINK_SRC_SILENCE);
	zassert_equal(play.underruns, 1U);
	zassert_equal(play.gap, UPLINK_GAP_ARMED);
	(void)refill(CAP);
	zassert_equal(next(), UPLINK_SRC_FRAME);
	zassert_equal(play.gap, UPLINK_GAP_ARMED);
	zassert_equal(next(), UPLINK_SRC_SILENCE);
	zassert_equal(play.gap, UPLINK_GAP_DONE);
	zassert_equal(play.underruns, 1U);
}

ZTEST(uplink_play, test_gap_at_refused)
{
	/* No clip playing. */
	zassert_equal(uplink_play_gap_at(&play, 0U, 10U), -EPERM);
	/* No gap at all. */
	zassert_equal(uplink_play_gap_at(&play, 0U, 0U), -EINVAL);
	uplink_play_start(&play, 3U);
	(void)refill(CAP);
	/* Past the end of the clip. */
	zassert_equal(uplink_play_gap_at(&play, 3U, 10U), -ERANGE);
	zassert_ok(uplink_play_gap_at(&play, 2U, 10U));
	/* Another gap armed. */
	zassert_equal(uplink_play_gap_at(&play, 2U, 10U), -EBUSY);
	zassert_equal(play.gap_at, 2U);
	uplink_play_start(&play, 3U);
	(void)refill(CAP);
	zassert_equal(next(), UPLINK_SRC_FRAME);
	/* A frame already handed out. */
	zassert_equal(uplink_play_gap_at(&play, 0U, 10U), -EALREADY);
	zassert_ok(uplink_play_gap_at(&play, 1U, 8U));
	zassert_equal(next(), UPLINK_SRC_SILENCE);
	/* Another gap held. */
	zassert_equal(play.gap, UPLINK_GAP_HELD);
	zassert_equal(uplink_play_gap_at(&play, 2U, 10U), -EBUSY);
	zassert_equal(next(), UPLINK_SRC_SILENCE);
	/* Done: a new one may be armed. */
	zassert_ok(uplink_play_gap_at(&play, 2U, 1U));
	zassert_equal(play.gap_at, 2U);
	/* An ended clip plays no more. */
	zassert_equal(next(), UPLINK_SRC_FRAME);
	zassert_equal(next(), UPLINK_SRC_SILENCE);
	zassert_equal(next(), UPLINK_SRC_FRAME);
	zassert_equal(next(), UPLINK_SRC_SILENCE);
	zassert_equal(play.state, UPLINK_PLAY_END);
	zassert_equal(uplink_play_gap_at(&play, 2U, 1U), -EPERM);
}

ZTEST(uplink_play, test_gap_at_and_play_stop)
{
	uplink_play_start(&play, 100U);
	(void)refill(CAP);
	zassert_ok(uplink_play_gap_at(&play, 1U, 1U));
	zassert_equal(next(), UPLINK_SRC_FRAME);
	zassert_equal(next(), UPLINK_SRC_SILENCE);
	zassert_equal(play.gap, UPLINK_GAP_DONE);
	/* Done stays readable after a stop, until the next play. */
	uplink_play_stop(&play);
	zassert_equal(play.gap, UPLINK_GAP_DONE);
	zassert_equal(play.gap_at, 1U);
	uplink_play_start(&play, 100U);
	zassert_equal(play.gap, UPLINK_GAP_NONE);
	zassert_equal(play.played, 0U);
	/* An armed or held gap ends with the play. */
	zassert_ok(uplink_play_gap_at(&play, 5U, 1U));
	uplink_play_stop(&play);
	zassert_equal(play.gap, UPLINK_GAP_NONE);
	uplink_play_start(&play, 100U);
	(void)refill(CAP);
	zassert_ok(uplink_play_gap_at(&play, 0U, 100U));
	zassert_equal(next(), UPLINK_SRC_SILENCE);
	zassert_equal(play.gap, UPLINK_GAP_HELD);
	uplink_play_stop(&play);
	zassert_equal(play.gap, UPLINK_GAP_NONE);
	/* And so does it with a restart. */
	uplink_play_start(&play, 100U);
	zassert_ok(uplink_play_gap_at(&play, 5U, 1U));
	uplink_play_start(&play, 100U);
	zassert_equal(play.gap, UPLINK_GAP_NONE);
}

ZTEST(uplink_play, test_gap_status)
{
	char buf[32];

	(void)uplink_play_gap_str(&play, buf, sizeof(buf));
	zassert_str_equal(buf, "none");
	uplink_play_start(&play, 100U);
	(void)refill(CAP);
	zassert_ok(uplink_play_gap_at(&play, 0U, 8U));
	(void)uplink_play_gap_str(&play, buf, sizeof(buf));
	zassert_str_equal(buf, "armed@0");
	zassert_equal(next(), UPLINK_SRC_SILENCE);
	(void)uplink_play_gap_str(&play, buf, sizeof(buf));
	zassert_str_equal(buf, "held@0");
	zassert_equal(next(), UPLINK_SRC_SILENCE);
	(void)uplink_play_gap_str(&play, buf, sizeof(buf));
	zassert_str_equal(buf, "done@0");
	play.gap = UPLINK_GAP_ARMED;
	play.gap_at = 4294967295U;
	zassert_equal(uplink_play_gap_str(&play, buf, sizeof(buf)), 16);
	zassert_str_equal(buf, "armed@4294967295");	play.gap = (enum uplink_gap)4;
	(void)uplink_play_gap_str(&play, buf, sizeof(buf));
	zassert_str_equal(buf, "?@4294967295");
}
