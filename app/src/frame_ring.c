/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include "frame_ring.h"

void frame_ring_init(struct frame_ring *r, uint8_t (*buf)[FRAME_RING_FRAME_LEN], uint32_t cap)
{
	r->buf = buf;
	r->cap = cap;
	frame_ring_reset(r);
}

void frame_ring_reset(struct frame_ring *r)
{
	r->head = 0U;
	r->count = 0U;
}

int frame_ring_put(struct frame_ring *r, const uint8_t *frame)
{
	uint32_t tail;

	if (r->count == r->cap) {
		return -ENOSPC;
	}

	tail = (r->head + r->count) % r->cap;
	memcpy(r->buf[tail], frame, FRAME_RING_FRAME_LEN);
	r->count++;
	return 0;
}

int frame_ring_get(struct frame_ring *r, uint8_t *frame)
{
	if (r->count == 0U) {
		return -ENODATA;
	}

	memcpy(frame, r->buf[r->head], FRAME_RING_FRAME_LEN);
	r->head = (r->head + 1U) % r->cap;
	r->count--;
	return 0;
}

uint32_t frame_ring_count(const struct frame_ring *r)
{
	return r->count;
}

uint32_t frame_ring_space(const struct frame_ring *r)
{
	return r->cap - r->count;
}
