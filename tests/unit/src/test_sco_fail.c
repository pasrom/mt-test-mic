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

ZTEST(sco_fail, test_fail_link)
{
	struct sco_fail f = {0};

	sco_fail_seen(&f);
	sco_fail_link(&f, true, 12U, 60U);
	(void)sco_link_str(&f.fail_link, buf, sizeof(buf));
	/* No failure: nothing to explain. */
	zassert_str_equal(buf, "none");
	sco_fail_set(&f, "voice_init", "msbc_link", -EINVAL);
	(void)sco_link_str(&f.fail_link, buf, sizeof(buf));
	zassert_str_equal(buf, "esco/7500/60");
}

ZTEST(sco_fail, test_fail_link_stays_with_its_failure)
{
	struct sco_fail f = {0};

	sco_fail_seen(&f);
	/* SCO comes with interval 0 and has 6 slots. */
	sco_fail_link(&f, false, 0U, 48U);
	sco_fail_set(&f, "voice_init", "msbc_link", -EINVAL);
	/* A later link that works keeps the refused one's parameters. */
	sco_fail_seen(&f);
	sco_fail_link(&f, true, 12U, 60U);
	(void)sco_link_str(&f.fail_link, buf, sizeof(buf));
	zassert_str_equal(buf, "sco/3750/48");
}

ZTEST(sco_fail, test_fail_link_unread)
{
	struct sco_fail f = {0};

	sco_fail_seen(&f);
	sco_fail_link(&f, true, 12U, 60U);
	/* The next link failed before its parameters were read. */
	sco_fail_seen(&f);
	sco_fail_set(&f, "info", NULL, -ENOTCONN);
	(void)sco_link_str(&f.fail_link, buf, sizeof(buf));
	zassert_str_equal(buf, "none");
}

ZTEST(sco_fail, test_last_link)
{
	struct sco_fail f = {0};

	(void)sco_link_str(&f.link, buf, sizeof(buf));
	zassert_str_equal(buf, "none");
	sco_fail_seen(&f);
	/* HFP T1: eSCO every 6 slots. Shown without a failure. */
	sco_fail_link(&f, true, 6U, 255U);
	(void)sco_link_str(&f.link, buf, sizeof(buf));
	zassert_str_equal(buf, "esco/3750/255");
	/* A new link drops the last one's parameters until its own are read. */
	sco_fail_seen(&f);
	(void)sco_link_str(&f.link, buf, sizeof(buf));
	zassert_str_equal(buf, "none");
}
