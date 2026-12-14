/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stdio.h>

#include "sco_fail.h"

void sco_fail_seen(struct sco_fail *f)
{
	f->seen++;
	f->link = (struct sco_link){0};
}

void sco_fail_link(struct sco_fail *f, bool esco, uint8_t interval, uint8_t mtu)
{
	f->link = (struct sco_link){
		.known = true,
		.esco = esco,
		.interval = interval,
		.mtu = mtu,
	};
}

void sco_fail_set(struct sco_fail *f, const char *step, const char *detail, int err)
{
	f->step = step;
	f->detail = detail;
	f->err = err;
	f->at = f->seen;
	f->fail_link = f->link;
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

int sco_fail_link_str(const struct sco_fail *f, char *buf, size_t size)
{
	const struct sco_link *l = &f->fail_link;

	/* Set by sco_fail_set() only, so known means a failure too. */
	if (!l->known) {
		return snprintf(buf, size, "none");
	}
	/* The controller reports no interval for SCO; voice_init() takes 6 slots. */
	return snprintf(buf, size, "%s/%u/%u", l->esco ? "esco" : "sco",
			(l->esco ? l->interval : 6U) * 625U, (unsigned int)l->mtu);
}
