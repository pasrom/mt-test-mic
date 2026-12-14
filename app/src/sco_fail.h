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

#include <stddef.h>
#include <stdint.h>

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
};

/* An audio link reached the hands-free callback. */
void sco_fail_seen(struct sco_fail *f);
/* step failed with err on the last link seen; detail names the part of
 * step that failed, or NULL.
 */
void sco_fail_set(struct sco_fail *f, const char *step, const char *detail, int err);
/* "none", "step:err@link" or "step/detail:err@link", and "never" for
 * "none" with no audio link seen at all; link is the number of the link
 * it failed on, to compare with seen. Returns what snprintf() returns.
 */
int sco_fail_str(const struct sco_fail *f, char *buf, size_t size);

#endif /* MT_TEST_MIC_SCO_FAIL_H_ */
