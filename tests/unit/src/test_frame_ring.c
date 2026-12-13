/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <zephyr/ztest.h>

#include "frame_ring.h"

#define CAP 4U

static uint8_t mem[CAP][FRAME_RING_FRAME_LEN];
static struct frame_ring ring;

static void *setup(void)
{
	return NULL;
}

static void before(void *f)
{
	ARG_UNUSED(f);
	memset(mem, 0, sizeof(mem));
	frame_ring_init(&ring, mem, CAP);
}

ZTEST_SUITE(frame_ring, NULL, setup, before, NULL, NULL);

static void frame(uint8_t *f, uint8_t tag)
{
	for (size_t i = 0; i < FRAME_RING_FRAME_LEN; i++) {
		f[i] = (uint8_t)(tag + i);
	}
}

ZTEST(frame_ring, test_empty)
{
	uint8_t f[FRAME_RING_FRAME_LEN];

	zassert_equal(frame_ring_count(&ring), 0U);
	zassert_equal(frame_ring_space(&ring), CAP);
	zassert_equal(frame_ring_get(&ring, f), -ENODATA);
}

ZTEST(frame_ring, test_fifo_order_across_the_wrap)
{
	uint8_t in[FRAME_RING_FRAME_LEN], out[FRAME_RING_FRAME_LEN];
	uint8_t next_in = 0U, next_out = 0U;

	/* Three rounds of three in, three out: the indices wrap around. */
	for (int round = 0; round < 3; round++) {
		for (int i = 0; i < 3; i++) {
			frame(in, next_in++);
			zassert_ok(frame_ring_put(&ring, in));
		}
		zassert_equal(frame_ring_count(&ring), 3U);
		zassert_equal(frame_ring_space(&ring), CAP - 3U);
		for (int i = 0; i < 3; i++) {
			uint8_t want[FRAME_RING_FRAME_LEN];

			zassert_ok(frame_ring_get(&ring, out));
			frame(want, next_out++);
			zassert_mem_equal(out, want, FRAME_RING_FRAME_LEN);
		}
	}
	zassert_equal(frame_ring_count(&ring), 0U);
}

ZTEST(frame_ring, test_full)
{
	uint8_t in[FRAME_RING_FRAME_LEN], out[FRAME_RING_FRAME_LEN], want[FRAME_RING_FRAME_LEN];

	for (uint8_t i = 0; i < CAP; i++) {
		frame(in, i);
		zassert_ok(frame_ring_put(&ring, in));
	}
	zassert_equal(frame_ring_space(&ring), 0U);
	frame(in, 99);
	zassert_equal(frame_ring_put(&ring, in), -ENOSPC);

	/* The refused frame did not replace the oldest one. */
	zassert_ok(frame_ring_get(&ring, out));
	frame(want, 0);
	zassert_mem_equal(out, want, FRAME_RING_FRAME_LEN);
}

ZTEST(frame_ring, test_reset)
{
	uint8_t in[FRAME_RING_FRAME_LEN], out[FRAME_RING_FRAME_LEN];

	frame(in, 1);
	zassert_ok(frame_ring_put(&ring, in));
	zassert_ok(frame_ring_put(&ring, in));
	frame_ring_reset(&ring);
	zassert_equal(frame_ring_count(&ring), 0U);
	zassert_equal(frame_ring_space(&ring), CAP);
	zassert_equal(frame_ring_get(&ring, out), -ENODATA);
}
