/*
 * SPDX-License-Identifier: Apache-2.0
 */

/* What became of the audio (SCO) links since boot: how many reached the
 * hands-free callback, and the last step that failed on one. Kept for the
 * status line, so that one "status" after a silent recording names the
 * cause. Without Bluetooth headers, for the unit tests.
 */

#ifndef MT_TEST_MIC_SCO_FAIL_H_
#define MT_TEST_MIC_SCO_FAIL_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* An audio link: eSCO or SCO, the interval in 625 us slots as the
 * controller reported it (0 for SCO), and the controller's SCO MTU over
 * HCI. known is false until they were read.
 */
struct sco_link {
	bool known;
	bool esco;
	uint8_t interval;
	uint8_t mtu;
};

struct sco_fail {
	/* Audio links the hands-free callback reported since boot. */
	uint32_t seen;
	/* The step that failed last, NULL for none, its error, and the link
	 * it failed on (the value of seen then).
	 */
	const char *step;
	const char *detail;
	int err;
	uint32_t at;
	/* The last link seen, and the one the failure was on: set by
	 * sco_fail_set() only, so a known fail_link means a failure too.
	 */
	struct sco_link link;
	struct sco_link fail_link;
};

/* An audio link reached the hands-free callback. */
void sco_fail_seen(struct sco_fail *f);
/* The controller's parameters of the last link seen. */
void sco_fail_link(struct sco_fail *f, bool esco, uint8_t interval, uint8_t mtu);
/* step failed with err on the last link seen; detail names the part of
 * step that failed, or NULL.
 */
void sco_fail_set(struct sco_fail *f, const char *step, const char *detail, int err);
/* "none", "step:err@link" or "step/detail:err@link", and "never" for
 * "none" with no audio link seen at all; link is the number of the link
 * it failed on, to compare with seen. Returns what snprintf() returns.
 */
int sco_fail_str(const struct sco_fail *f, char *buf, size_t size);
/* A link as "esco/7500/60" (type, interval in us, MTU), or "none" when its
 * parameters were not read: f->link is the last link seen, f->fail_link the
 * one the last failure was on ("none" without a failure). SCO has a fixed
 * interval of 6 slots, 3750 us. Returns what snprintf() returns.
 */
int sco_link_str(const struct sco_link *l, char *buf, size_t size);

#endif /* MT_TEST_MIC_SCO_FAIL_H_ */
