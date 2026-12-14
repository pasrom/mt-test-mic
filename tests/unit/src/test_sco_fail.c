/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdio.h>

#include <zephyr/ztest.h>

#include "sco_fail.h"

ZTEST_SUITE(sco_fail, NULL, NULL, NULL, NULL, NULL);

static char buf[48];

ZTEST(sco_fail, test_never_seen)
{
	struct sco_fail f = {0};

	(void)sco_fail_str(&f, buf, sizeof(buf));
	zassert_str_equal(buf, "never");
}

ZTEST(sco_fail, test_seen_without_failure)
{
	struct sco_fail f = {0};

	sco_fail_seen(&f);
	sco_fail_seen(&f);
	zassert_equal(f.seen, 2U);
	(void)sco_fail_str(&f, buf, sizeof(buf));
	zassert_str_equal(buf, "none");
}

ZTEST(sco_fail, test_step)
{
	struct sco_fail f = {0};

	sco_fail_seen(&f);
	sco_fail_set(&f, "codec_init", NULL, -EINVAL);
	(void)sco_fail_str(&f, buf, sizeof(buf));
	zassert_str_equal(buf, "codec_init:-22@1");
}

ZTEST(sco_fail, test_step_and_detail)
{
	struct sco_fail f = {0};

	sco_fail_seen(&f);
	sco_fail_seen(&f);
	sco_fail_set(&f, "voice_init", "connect", -EBUSY);
	(void)sco_fail_str(&f, buf, sizeof(buf));
	zassert_str_equal(buf, "voice_init/connect:-16@2");
}

ZTEST(sco_fail, test_last_failure_stays)
{
	struct sco_fail f = {0};
	char want[24];

	sco_fail_seen(&f);
	sco_fail_set(&f, "voice_init", "connect", -EBUSY);
	/* A later link that works does not hide an earlier failure, and the
	 * failure keeps the number of its link.
	 */
	sco_fail_seen(&f);
	(void)sco_fail_str(&f, buf, sizeof(buf));
	zassert_str_equal(buf, "voice_init/connect:-16@1");
	zassert_equal(f.seen, 2U);
	sco_fail_seen(&f);
	sco_fail_set(&f, "info", NULL, -ENOTCONN);
	(void)sco_fail_str(&f, buf, sizeof(buf));
	/* The errno values differ between libcs. */
	(void)snprintf(want, sizeof(want), "info:%d@3", -ENOTCONN);
	zassert_str_equal(buf, want);
}

ZTEST(sco_fail, test_short_buffer)
{
	struct sco_fail f = {0};
	char small[6];

	sco_fail_set(&f, "voice_init", "connect", -EBUSY);
	zassert_equal(sco_fail_str(&f, small, sizeof(small)), 24);
	zassert_str_equal(small, "voice");
}
