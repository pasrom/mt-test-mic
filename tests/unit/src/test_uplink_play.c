/*
 * SPDX-License-Identifier: Apache-2.0
 */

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
