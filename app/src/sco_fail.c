/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stdio.h>

#include "sco_fail.h"

void sco_fail_seen(struct sco_fail *f)
{
	f->seen++;
}

void sco_fail_set(struct sco_fail *f, const char *step, const char *detail, int err)
{
	f->step = step;
	f->detail = detail;
	f->err = err;
	f->at = f->seen;
}

int sco_fail_str(const struct sco_fail *f, char *buf, size_t size)
{
	if (f->step == NULL) {
		return snprintf(buf, size, "%s", (f->seen == 0U) ? "never" : "none");
	}
	if (f->detail == NULL) {
		return snprintf(buf, size, "%s:%d@%u", f->step, f->err, f->at);
	}
	return snprintf(buf, size, "%s/%s:%d@%u", f->step, f->detail, f->err, f->at);
}
