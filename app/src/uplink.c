/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdio.h>

#include <zephyr/kernel.h>
#include <zephyr/spinlock.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include "clip_fmt.h"
#include "uplink.h"

BUILD_ASSERT(CLIP_FRAME_LEN == FRAME_RING_FRAME_LEN);
/* With asynchronous flash access and no work queue of its own, the ESP32
 * flash driver runs reads on the system work queue and waits for them: the
 * refill below, itself on that queue, would wait for itself.
 */
BUILD_ASSERT(!IS_ENABLED(CONFIG_ESP_FLASH_ASYNC) || IS_ENABLED(CONFIG_ESP_FLASH_ASYNC_WORK));

/* 64 frames are 480 ms of audio. The refill tops the ring up from flash once
 * it is half empty.
 */
#define RING_FRAMES   64U
#define REFILL_FRAMES 8U

static struct k_spinlock lock;
static uint8_t ring_mem[RING_FRAMES][FRAME_RING_FRAME_LEN];
static struct frame_ring ring;
static struct uplink_play play;

static const struct flash_area *fa;
static struct clip_info clip;
static int clip_err = -ENOENT;

static void refill_handler(struct k_work *work);
static K_WORK_DEFINE(refill_work, refill_handler);

static void refill_handler(struct k_work *work)
{
	/* Static: the system work queue stack is small. Only this work uses it. */
	static uint8_t chunk[REFILL_FRAMES][CLIP_FRAME_LEN];

	ARG_UNUSED(work);

	while (true) {
		struct uplink_refill r;
		int err;

		K_SPINLOCK(&lock) {
			r = uplink_play_refill_plan(&play, REFILL_FRAMES);
		}
		if (r.n == 0U) {
			return;
		}

		err = flash_area_read(fa, clip_frame_offset(r.pos), chunk, r.n * CLIP_FRAME_LEN);
		if (err) {
			bool stopped;

			/* Once: the play stops here, so no refill follows. A play
			 * or stop that came in between is left alone.
			 */
			K_SPINLOCK(&lock) {
				stopped = uplink_play_refill_failed(&play, r);
			}
			if (stopped) {
				printk("clip: flash read failed (err %d), play stopped\n", err);
			}
			return;
		}

		K_SPINLOCK(&lock) {
			(void)uplink_play_refill_done(&play, r, chunk);
		}
	}
}

static int clip_check(void)
{
	/* Static: read at boot only, in large steps to keep the boot short. */
	static uint8_t buf[4096];
	uint32_t crc = 0U;
	uint32_t len;
	int err;

	BUILD_ASSERT(sizeof(buf) >= CLIP_HDR_LEN);

	err = flash_area_read(fa, 0, buf, CLIP_HDR_LEN);
	if (err) {
		return err;
	}

	err = clip_hdr_parse(buf, (uint32_t)fa->fa_size, &clip);
	if (err) {
		return err;
	}

	len = clip.frames * CLIP_FRAME_LEN;
	for (uint32_t off = 0; off < len; off += sizeof(buf)) {
		uint32_t n = MIN(sizeof(buf), len - off);

		err = flash_area_read(fa, clip_frame_offset(0) + off, buf, n);
		if (err) {
			return err;
		}
		crc = crc32_ieee_update(crc, buf, n);
	}

	return (crc == clip.crc32) ? 0 : -EBADMSG;
}

int uplink_init(void)
{
	int64_t t0 = k_uptime_get();
	int err;

	frame_ring_init(&ring, ring_mem, RING_FRAMES);
	uplink_play_init(&play, &ring);

	err = flash_area_open(PARTITION_ID(clip_partition), &fa);
	if (err) {
		printk("clip: no partition (err %d)\n", err);
		return err;
	}

	clip_err = clip_check();
	if (clip_err == 0) {
		printk("clip: %u frames, %u ms, checked in %lld ms\n", clip.frames,
		       clip.frames * 15U / 2U, k_uptime_get() - t0);
	} else {
		printk("clip: none (err %d)\n", clip_err);
	}
	return clip_err;
}

int uplink_play_clip(void)
{
	if (clip_err != 0) {
		return -ENOENT;
	}

	K_SPINLOCK(&lock) {
		uplink_play_start(&play, clip.frames);
	}
	k_work_submit(&refill_work);
	return 0;
}

void uplink_sco_started(void)
{
	if (IS_ENABLED(CONFIG_APP_CLIP_AUTOPLAY) && clip_err == 0) {
		(void)uplink_play_clip();
	}
}

void uplink_stop(void)
{
	K_SPINLOCK(&lock) {
		uplink_play_stop(&play);
	}
}

int uplink_gap_at(uint32_t at, uint32_t ms)
{
	int err;

	K_SPINLOCK(&lock) {
		err = uplink_play_gap_at(&play, at, ms);
	}
	return err;
}

enum uplink_src uplink_next(uint8_t frame[FRAME_RING_FRAME_LEN], bool hold, uint32_t *gen)
{
	enum uplink_src src;
	bool refill;

	K_SPINLOCK(&lock) {
		src = uplink_play_next(&play, frame, hold, &refill);
		*gen = play.generation;
	}

	if (refill) {
		k_work_submit(&refill_work);
	}
	return src;
}

void uplink_sent(uint32_t gen)
{
	K_SPINLOCK(&lock) {
		uplink_play_sent(&play, gen);
	}
}

void uplink_status(char *buf, size_t size)
{
	struct uplink_play p;

	K_SPINLOCK(&lock) {
		p = play;
	}

	if (clip_err == 0) {
		char sha[2 * CLIP_SHA256_LEN + 1];
		char gap[24];

		(void)bin2hex(clip.sha256, sizeof(clip.sha256), sha, sizeof(sha));
		(void)uplink_play_gap_str(&p, gap, sizeof(gap));
		(void)snprintf(buf, size,
			       " clip=%s clip_frames=%u play=%s sent=%u underruns=%u played=%u"
			       " sched_gap=%s",
			       sha, clip.frames, uplink_play_state_name(p.state), p.sent,
			       p.underruns, p.played, gap);
	} else {
		(void)snprintf(buf, size, " clip=none clip_err=%d play=%s", clip_err,
			       uplink_play_state_name(p.state));
	}
}
