/*
 * SPDX-License-Identifier: Apache-2.0
 */

/* A ring of fixed-size frames. Not locked: the caller serialises access. */

#ifndef MT_TEST_MIC_FRAME_RING_H_
#define MT_TEST_MIC_FRAME_RING_H_

#include <stdint.h>

/* One mSBC frame without the H2 header and the pad byte. */
#define FRAME_RING_FRAME_LEN 57U

struct frame_ring {
	uint8_t (*buf)[FRAME_RING_FRAME_LEN];
	uint32_t cap;
	uint32_t head;
	uint32_t count;
};

void frame_ring_init(struct frame_ring *r, uint8_t (*buf)[FRAME_RING_FRAME_LEN], uint32_t cap);
void frame_ring_reset(struct frame_ring *r);
/* Returns 0, or -ENOSPC when the ring is full. */
int frame_ring_put(struct frame_ring *r, const uint8_t *frame);
/* Returns 0, or -ENODATA when the ring is empty. */
int frame_ring_get(struct frame_ring *r, uint8_t *frame);
uint32_t frame_ring_count(const struct frame_ring *r);
uint32_t frame_ring_space(const struct frame_ring *r);

#endif /* MT_TEST_MIC_FRAME_RING_H_ */
