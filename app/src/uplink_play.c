/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdio.h>

#include "uplink_play.h"

#define MIN_U32(a, b) ((a) < (b) ? (a) : (b))

void uplink_play_init(struct uplink_play *p, struct frame_ring *ring)
{
	*p = (struct uplink_play){.ring = ring, .state = UPLINK_PLAY_TONE};
}

void uplink_play_start(struct uplink_play *p, uint32_t frames)
{
	frame_ring_reset(p->ring);
	p->generation++;
	p->frames = frames;
	p->read_pos = 0U;
	p->sent = 0U;
	p->underruns = 0U;
	p->played = 0U;
	p->gap = UPLINK_GAP_NONE;
	p->state = UPLINK_PLAY_CLIP;
}

void uplink_play_stop(struct uplink_play *p)
{
	frame_ring_reset(p->ring);
	p->generation++;
	p->state = UPLINK_PLAY_TONE;
	if (p->gap != UPLINK_GAP_DONE) {
		p->gap = UPLINK_GAP_NONE;
	}
}

struct uplink_refill uplink_play_refill_plan(const struct uplink_play *p, uint32_t max)
{
	struct uplink_refill r = {.gen = p->generation, .pos = p->read_pos, .n = 0U};

	if (p->state == UPLINK_PLAY_CLIP) {
		r.n = MIN_U32(frame_ring_space(p->ring), max);
		r.n = MIN_U32(r.n, p->frames - p->read_pos);
	}
	return r;
}

bool uplink_play_refill_done(struct uplink_play *p, struct uplink_refill r,
			     uint8_t (*frames)[FRAME_RING_FRAME_LEN])
{
	if (r.gen != p->generation) {
		return false;
	}
	for (uint32_t i = 0; i < r.n; i++) {
		(void)frame_ring_put(p->ring, frames[i]);
	}
	p->read_pos = r.pos + r.n;
	return true;
}

bool uplink_play_refill_failed(struct uplink_play *p, struct uplink_refill r)
{
	if (r.gen != p->generation) {
		return false;
	}
	/* Frames still in the ring would play after the failure: drop them. */
	frame_ring_reset(p->ring);
	p->state = UPLINK_PLAY_ERROR;
	return true;
}

enum uplink_src uplink_play_next(struct uplink_play *p, uint8_t frame[FRAME_RING_FRAME_LEN],
				 bool hold, bool *refill)
{
	*refill = false;

	if (p->state == UPLINK_PLAY_TONE) {
		return UPLINK_SRC_TONE;
	}
	if (hold || p->state == UPLINK_PLAY_ERROR) {
		/* Muted or in a gap: silence, and the clip waits where it is. */
		return UPLINK_SRC_SILENCE;
	}
	if (p->gap == UPLINK_GAP_ARMED && p->played == p->gap_at) {
		p->gap = UPLINK_GAP_HELD;
	}
	if (p->gap == UPLINK_GAP_HELD) {
		/* The scheduled gap: the clip waits at gap_at. */
		if (--p->gap_left == 0U) {
			p->gap = UPLINK_GAP_DONE;
		}
		return UPLINK_SRC_SILENCE;
	}
	if (frame_ring_get(p->ring, frame) == 0) {
		p->played++;
		*refill = frame_ring_count(p->ring) < p->ring->cap / 2U;
		return UPLINK_SRC_FRAME;
	}
	if (p->state == UPLINK_PLAY_CLIP) {
		if (p->read_pos >= p->frames) {
			p->state = UPLINK_PLAY_END;
		} else {
			p->underruns++;
			*refill = true;
		}
	}
	return UPLINK_SRC_SILENCE;
}

const char *uplink_play_state_name(enum uplink_play_state state)
{
	static const char *const name[] = {"tone", "clip", "end", "error"};

	return (state < sizeof(name) / sizeof(name[0])) ? name[state] : "?";
}

void uplink_play_sent(struct uplink_play *p, uint32_t gen)
{
	/* A frame of a play that was stopped or restarted meanwhile does not
	 * count for the new one.
	 */
	if (gen == p->generation) {
		p->sent++;
	}
}

int uplink_play_gap_at(struct uplink_play *p, uint32_t at, uint32_t ms)
{
	if (ms == 0U) {
		return -EINVAL;
	}
	if (p->state != UPLINK_PLAY_CLIP) {
		return -EPERM;
	}
	if (p->gap == UPLINK_GAP_ARMED || p->gap == UPLINK_GAP_HELD) {
		return -EBUSY;
	}
	if (at < p->played) {
		return -EALREADY;
	}
	if (at >= p->frames) {
		return -ERANGE;
	}
	p->gap_at = at;
	p->gap_left = UPLINK_GAP_FRAMES(ms);
	p->gap = UPLINK_GAP_ARMED;
	return 0;
}

int uplink_play_gap_str(const struct uplink_play *p, char *buf, size_t size)
{
	static const char *const name[] = {"none", "armed", "held", "done"};

	if (p->gap == UPLINK_GAP_NONE) {
		return snprintf(buf, size, "none");
	}
	return snprintf(buf, size, "%s@%u",
			(p->gap < ARRAY_SIZE(name)) ? name[p->gap] : "?", p->gap_at);
}
