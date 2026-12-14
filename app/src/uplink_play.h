/*
 * SPDX-License-Identifier: Apache-2.0
 */

/* State of the clip playback behind the mSBC uplink, without flash, locks or
 * threads: uplink.c holds the lock and reads the flash. The voice TX thread
 * takes one frame per SCO interval; a refill moves frames from flash into the
 * ring in chunks, and a play or stop in between makes it drop what it read.
 */

#ifndef MT_TEST_MIC_UPLINK_PLAY_H_
#define MT_TEST_MIC_UPLINK_PLAY_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/sys/util.h>

#include "frame_ring.h"

enum uplink_src {
	/* Encode the PCM of the tone. */
	UPLINK_SRC_TONE,
	/* Send the frame handed out. */
	UPLINK_SRC_FRAME,
	/* Encode silence: the clip ended or failed, or its next frame is late. */
	UPLINK_SRC_SILENCE,
};

enum uplink_play_state {
	UPLINK_PLAY_TONE,
	UPLINK_PLAY_CLIP,
	UPLINK_PLAY_END,
	/* A flash read failed: the ring is dropped, silence, and no more refills
	 * until a play or stop.
	 */
	UPLINK_PLAY_ERROR,
};

/* A gap scheduled at a frame of the clip ("gap <ms> at <frame>"). */
enum uplink_gap {
	UPLINK_GAP_NONE,
	/* Waits for the frame. */
	UPLINK_GAP_ARMED,
	/* Silence in place of the clip, which then goes on at that frame. */
	UPLINK_GAP_HELD,
	/* Over; gap_at stays readable until the next play. */
	UPLINK_GAP_DONE,
};

/* SCO intervals of 7.5 ms for a gap of ms, rounded up. */
#define UPLINK_GAP_FRAMES(ms) DIV_ROUND_UP((ms) * 2U, 15U)

struct uplink_play {
	struct frame_ring *ring;
	enum uplink_play_state state;
	/* Changes with every play and stop. */
	uint32_t generation;
	/* Frames of the clip, frames read into the ring, frames sent (counted
	 * when the send succeeded).
	 */
	uint32_t frames;
	uint32_t read_pos;
	uint32_t sent;
	uint32_t underruns;
	/* Frames of the clip handed out: the position of the next one. */
	uint32_t played;
	enum uplink_gap gap;
	/* The frame the scheduled gap starts at, and its intervals left. */
	uint32_t gap_at;
	uint32_t gap_left;
};

/* A refill: read n frames from frame pos on, then hand them over with the
 * generation it was planned with.
 */
struct uplink_refill {
	uint32_t gen;
	uint32_t pos;
	uint32_t n;
};

void uplink_play_init(struct uplink_play *p, struct frame_ring *ring);
/* Play a clip of the given frames from its start. */
void uplink_play_start(struct uplink_play *p, uint32_t frames);
/* Back to the tone. */
void uplink_play_stop(struct uplink_play *p);
/* The next refill, at most max frames; n is 0 when nothing is to be read. */
struct uplink_refill uplink_play_refill_plan(const struct uplink_play *p, uint32_t max);
/* Put the frames read for the plan into the ring. Returns false, and drops
 * them, when a play or stop came in between.
 */
bool uplink_play_refill_done(struct uplink_play *p, struct uplink_refill r,
			     uint8_t (*frames)[FRAME_RING_FRAME_LEN]);
/* The flash read for the plan failed: stop playing and return true, unless a
 * play or stop came in between (false).
 */
bool uplink_play_refill_failed(struct uplink_play *p, struct uplink_refill r);
/* Once per SCO interval. Copies a frame into frame for UPLINK_SRC_FRAME; sets
 * *refill when the ring should be topped up. hold: the console holds the
 * uplink silent (mute or gap); a clip then waits at its position.
 */
enum uplink_src uplink_play_next(struct uplink_play *p, uint8_t frame[FRAME_RING_FRAME_LEN],
				 bool hold, bool *refill);
/* Schedule a gap of ms in place of the clip from frame at on: the clip
 * waits there and goes on with that frame after the gap. Returns 0, -EPERM
 * when no clip is playing, -EBUSY when a gap is armed or held, -EALREADY
 * when frame at was handed out already, -ERANGE when the clip ends before it,
 * -EINVAL for a gap of 0 ms.
 */
int uplink_play_gap_at(struct uplink_play *p, uint32_t at, uint32_t ms);
/* "none", "armed@<frame>", "held@<frame>" or "done@<frame>". Returns what
 * snprintf() returns.
 */
int uplink_play_gap_str(const struct uplink_play *p, char *buf, size_t size);
/* A frame handed out was sent; gen is the generation it was handed out in. */
void uplink_play_sent(struct uplink_play *p, uint32_t gen);
const char *uplink_play_state_name(enum uplink_play_state state);

#endif /* MT_TEST_MIC_UPLINK_PLAY_H_ */
