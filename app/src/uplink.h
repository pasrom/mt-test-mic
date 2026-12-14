/*
 * SPDX-License-Identifier: Apache-2.0
 */

/* Source of the mSBC uplink: the test tone, or prepared frames from the clip
 * in flash. The voice TX thread asks for one frame per SCO interval.
 */

#ifndef MT_TEST_MIC_UPLINK_H_
#define MT_TEST_MIC_UPLINK_H_

#include <stddef.h>
#include <stdint.h>

#include "uplink_play.h"

#if defined(CONFIG_APP_CLIP)

/* Read and check the clip in flash. */
int uplink_init(void);
/* Play the clip from its start. -ENOENT when there is no valid clip. */
int uplink_play_clip(void);
/* For the voice TX setup: an mSBC link started. */
void uplink_sco_started(void);
/* Back to the tone. */
void uplink_stop(void);
/* "gap <ms> at <frame>": see uplink_play_gap_at(). */
int uplink_gap_at(uint32_t at, uint32_t ms);
/* For the voice TX thread, once per SCO interval; hold: muted or in a gap.
 * *gen is for uplink_sent().
 */
enum uplink_src uplink_next(uint8_t frame[FRAME_RING_FRAME_LEN], bool hold, uint32_t *gen);
/* For the voice TX thread: the frame from uplink_next() was sent. */
void uplink_sent(uint32_t gen);
/* The clip and the play state as fields for the console's status line,
 * starting with a space.
 */
void uplink_status(char *buf, size_t size);

#else

static inline void uplink_sco_started(void)
{
}

static inline enum uplink_src uplink_next(uint8_t frame[FRAME_RING_FRAME_LEN], bool hold,
					  uint32_t *gen)
{
	(void)frame;
	(void)hold;
	*gen = 0U;
	return UPLINK_SRC_TONE;
}

static inline void uplink_sent(uint32_t gen)
{
	(void)gen;
}

#endif /* CONFIG_APP_CLIP */

#endif /* MT_TEST_MIC_UPLINK_H_ */
