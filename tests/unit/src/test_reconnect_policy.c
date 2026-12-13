/*
 * SPDX-License-Identifier: Apache-2.0
 */

/* Every row of the README policy table, against the defaults of app/Kconfig. */

#include <zephyr/ztest.h>

#include "reconnect_policy.h"

#define LOCAL_HOST_TERM  BT_HCI_ERR_LOCALHOST_TERM_CONN
#define REMOTE_USER_TERM BT_HCI_ERR_REMOTE_USER_TERM_CONN
#define REMOTE_POWER_OFF BT_HCI_ERR_REMOTE_POWER_OFF

static const struct rc_config cfg = {
	.retry_ms = 1000,
	.retry_max_ms = 60000,
	.slow_retry_ms = 30000,
	.slow_retry_max_ms = 300000,
	.auth_failures = 2,
	.auth_retry_ms = 300000,
	.auth_refused_retry_ms = 600000,
	.peer_grace_ms = 8000,
	.step_timeout_ms = 40000,
};

static struct rc_policy p;

static void before(void *f)
{
	ARG_UNUSED(f);
	rc_init(&p, &cfg);
}

ZTEST_SUITE(reconnect_policy, NULL, NULL, before, NULL, NULL);

static void expect_pages(const uint32_t *delays, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		zassert_equal(rc_page_retry(&p), delays[i], "page %zu", i);
	}
}

/* A working connection with an SLC, as after a pairing or a reconnect. */
static void connected(bool outgoing)
{
	rc_link_up(&p, outgoing);
	rc_slc_up(&p);
}

ZTEST(reconnect_policy, test_no_paging_without_reason)
{
	zassert_equal(p.page_mode, RC_PAGE_NONE);
	zassert_equal(rc_page_retry(&p), RC_NONE);
}

ZTEST(reconnect_policy, test_boot_fast_backoff)
{
	static const uint32_t d[] = {1000, 2000, 4000, 8000, 16000, 32000, 60000, 60000};

	rc_boot_with_bond(&p);
	zassert_equal(p.page_mode, RC_PAGE_FAST);
	expect_pages(d, ARRAY_SIZE(d));
}

ZTEST(reconnect_policy, test_link_loss_fast_after_grace)
{
	static const uint32_t d[] = {2000, 4000, 8000, 16000, 32000, 60000, 60000};

	connected(false);
	zassert_true(rc_is_link_loss(BT_HCI_ERR_CONN_TIMEOUT));
	zassert_true(rc_is_link_loss(BT_HCI_ERR_LL_RESP_TIMEOUT));
	/* The peer gets the grace time first, then the doubling goes on. */
	zassert_equal(rc_link_down(&p, BT_HCI_ERR_CONN_TIMEOUT), 8000);
	zassert_equal(p.page_mode, RC_PAGE_FAST);
	expect_pages(d, ARRAY_SIZE(d));

	connected(true);
	zassert_equal(rc_link_down(&p, BT_HCI_ERR_LL_RESP_TIMEOUT), 8000);
	zassert_equal(p.page_mode, RC_PAGE_FAST);
}

ZTEST(reconnect_policy, test_peer_close_slow)
{
	static const uint32_t d[] = {60000, 120000, 240000, 300000, 300000};
	static const uint8_t reasons[] = {REMOTE_USER_TERM, REMOTE_POWER_OFF, LOCAL_HOST_TERM,
					  BT_HCI_ERR_AUTH_FAIL, BT_HCI_ERR_CONN_FAIL_TO_ESTAB};

	for (size_t i = 0; i < ARRAY_SIZE(reasons); i++) {
		rc_init(&p, &cfg);
		connected(false);
		zassert_false(rc_is_link_loss(reasons[i]));
		zassert_equal(rc_link_down(&p, reasons[i]), 30000, "reason 0x%02x", reasons[i]);
		zassert_equal(p.page_mode, RC_PAGE_SLOW);
	}
	expect_pages(d, ARRAY_SIZE(d));
}

ZTEST(reconnect_policy, test_peer_closes_our_link_without_slc)
{
	rc_boot_with_bond(&p);
	(void)rc_page_retry(&p);
	rc_link_up(&p, true);
	zassert_equal(rc_link_down(&p, REMOTE_USER_TERM), 30000);
	zassert_equal(p.page_mode, RC_PAGE_SLOW);
}

ZTEST(reconnect_policy, test_short_visit_keeps_mode_and_pauses)
{
	/* Fast paging after a boot, three pages out. */
	rc_boot_with_bond(&p);
	(void)rc_page_retry(&p);
	(void)rc_page_retry(&p);
	(void)rc_page_retry(&p);

	/* The peer connects and goes without an SLC: paging goes on as before. */
	rc_link_up(&p, false);
	zassert_equal(rc_link_down(&p, REMOTE_USER_TERM), 8000);
	zassert_equal(p.page_mode, RC_PAGE_FAST);

	/* So does a link of ours that we closed ourselves. */
	rc_link_up(&p, true);
	rc_link_closing(&p);
	zassert_equal(rc_link_down(&p, LOCAL_HOST_TERM), 16000);
	zassert_equal(p.page_mode, RC_PAGE_FAST);
}

ZTEST(reconnect_policy, test_close_after_pairing_is_slow)
{
	/* Bonded by a first pairing, no paging yet. */
	rc_bonded(&p);
	rc_link_up(&p, false);
	zassert_equal(rc_link_down(&p, REMOTE_USER_TERM), 30000);
	zassert_equal(p.page_mode, RC_PAGE_SLOW);
}

ZTEST(reconnect_policy, test_two_unanswered_authentications_rare_paging)
{
	/* First failure: the link is kept for the step timeout, then closed. */
	rc_boot_with_bond(&p);
	(void)rc_page_retry(&p);
	rc_link_up(&p, true);
	zassert_equal(rc_auth_failed(&p, false, true, false), 40000);
	zassert_false(rc_auth_given_up(&p));
	/* The timeout it ends with is no lost link. */
	zassert_equal(rc_link_down(&p, BT_HCI_ERR_LL_RESP_TIMEOUT), 30000);
	zassert_equal(p.page_mode, RC_PAGE_SLOW);

	/* Second failure in a row: rare paging, not doubled, without end. */
	rc_link_up(&p, true);
	zassert_equal(rc_auth_failed(&p, false, true, false), 40000);
	zassert_true(rc_auth_given_up(&p));
	zassert_equal(p.page_mode, RC_PAGE_AUTH);
	zassert_equal(rc_link_down(&p, BT_HCI_ERR_LL_RESP_TIMEOUT), 300000);
	for (int i = 0; i < 20; i++) {
		zassert_equal(rc_page_retry(&p), 300000);
	}

	/* Further failures keep it there; nothing here deletes the bond. */
	rc_link_up(&p, true);
	(void)rc_auth_failed(&p, false, true, false);
	zassert_equal(p.auth_failures, cfg.auth_failures);
	zassert_equal(rc_link_down(&p, REMOTE_USER_TERM), 300000);
}

ZTEST(reconnect_policy, test_key_missing_or_auth_failure_paging_every_10_min)
{
	rc_boot_with_bond(&p);
	rc_link_up(&p, true);
	/* 0x06 key missing or 0x05 authentication failure: refused. */
	zassert_equal(rc_auth_failed(&p, true, true, false), 40000);
	zassert_true(rc_auth_given_up(&p));
	zassert_equal(p.page_mode, RC_PAGE_AUTH);
	zassert_equal(rc_link_down(&p, LOCAL_HOST_TERM), 600000);
	for (int i = 0; i < 20; i++) {
		zassert_equal(rc_page_retry(&p), 600000);
	}
}

ZTEST(reconnect_policy, test_failure_after_link_end)
{
	/* No link and no page out: page again, slow. */
	rc_boot_with_bond(&p);
	zassert_equal(rc_auth_failed(&p, false, false, false), 30000);
	zassert_equal(p.page_mode, RC_PAGE_SLOW);

	/* A page is out: its result decides. */
	rc_init(&p, &cfg);
	rc_boot_with_bond(&p);
	zassert_equal(rc_auth_failed(&p, false, false, true), RC_NONE);
	zassert_equal(p.page_mode, RC_PAGE_FAST);
}

ZTEST(reconnect_policy, test_slc_clears_auth_state)
{
	rc_boot_with_bond(&p);
	rc_link_up(&p, true);
	(void)rc_auth_failed(&p, true, true, false);
	zassert_true(rc_auth_given_up(&p));

	rc_slc_up(&p);
	zassert_equal(p.auth_failures, 0);
	zassert_false(p.auth_refused);
	zassert_false(p.link_auth_failed);
	zassert_equal(p.page_mode, RC_PAGE_NONE);
	zassert_equal(p.backoff_ms, cfg.retry_ms);
}

ZTEST(reconnect_policy, test_authentication_ok_ends_rare_paging)
{
	rc_boot_with_bond(&p);
	rc_link_up(&p, true);
	(void)rc_auth_failed(&p, false, true, false);
	(void)rc_auth_failed(&p, false, true, false);
	zassert_equal(p.page_mode, RC_PAGE_AUTH);

	rc_auth_ok(&p);
	zassert_false(rc_auth_given_up(&p));
	zassert_false(p.link_auth_failed);
	/* Should this link end without an SLC, the peer closed it. */
	zassert_equal(p.page_mode, RC_PAGE_SLOW);
	zassert_equal(rc_link_down(&p, REMOTE_USER_TERM), 30000);
}

ZTEST(reconnect_policy, test_one_failure_then_success_starts_over)
{
	rc_boot_with_bond(&p);
	rc_link_up(&p, true);
	(void)rc_auth_failed(&p, false, true, false);
	rc_auth_ok(&p);
	rc_link_up(&p, true);
	(void)rc_auth_failed(&p, false, true, false);
	/* Not two in a row. */
	zassert_false(rc_auth_given_up(&p));
}

ZTEST(reconnect_policy, test_missed_link_end_is_a_link_loss)
{
	connected(false);
	zassert_true(rc_is_link_loss(RC_REASON_MISSED));
	zassert_equal(rc_link_down(&p, RC_REASON_MISSED), 8000);
	zassert_equal(p.page_mode, RC_PAGE_FAST);
}

ZTEST(reconnect_policy, test_step_backoff)
{
	static const uint32_t d[] = {8000, 8000, 8000, 8000, 16000, 32000, 60000, 60000};

	rc_link_up(&p, true);
	for (size_t i = 0; i < ARRAY_SIZE(d); i++) {
		zassert_equal(rc_step_backoff(&p), d[i], "try %zu", i);
	}

	/* A new link starts over. */
	rc_link_up(&p, true);
	zassert_equal(p.step_backoff_ms, cfg.retry_ms);
}

ZTEST(reconnect_policy, test_page_result)
{
	/* A peripheral-role link is the peer's own, never taken for our page. */
	zassert_equal(rc_page_result(false, false), RC_PAGE_PEER_CONNECTING);
	zassert_equal(rc_page_result(true, false), RC_PAGE_PEER_CONNECTED);
	zassert_equal(rc_page_result(true, true), RC_PAGE_PEER_CONNECTED);
	zassert_equal(rc_page_result(false, true), RC_PAGE_OURS);
}

ZTEST(reconnect_policy, test_unbonded_up)
{
	/* Nothing tracked: a peer that may pair. */
	zassert_equal(rc_unbonded_up(false, false), RC_UNBONDED_PAIR);
	/* Another ACL while one is tracked: not ours to take. */
	zassert_equal(rc_unbonded_up(true, false), RC_UNBONDED_IGNORE);
	/* Our page, answered after "forget": tracked and closed, never ignored,
	 * or its end would not be seen and the link slot stays taken.
	 */
	zassert_equal(rc_unbonded_up(true, true), RC_UNBONDED_TRACK_AND_CLOSE);
}

ZTEST(reconnect_policy, test_check_acts_on_differences_seen_twice)
{
	const uint32_t a = BIT(0), b = BIT(1);
	uint32_t pending = 0;

	/* First look: a is new, nothing is acted on. */
	zassert_equal(pending & a, 0);
	pending = rc_check_pending(a, pending);
	zassert_equal(pending, a);

	/* Second look finds a again: acted on (it was pending), b is new. */
	zassert_equal(pending & a, a);
	pending = rc_check_pending(a | b, pending);
	zassert_equal(pending, b);

	/* b went away by itself: nothing pending. */
	pending = rc_check_pending(0, pending);
	zassert_equal(pending, 0);
}

ZTEST(reconnect_policy, test_bonded_starts_from_scratch)
{
	rc_boot_with_bond(&p);
	(void)rc_page_retry(&p);
	(void)rc_page_retry(&p);
	rc_bonded(&p);
	zassert_equal(p.page_mode, RC_PAGE_NONE);
	zassert_equal(p.backoff_ms, cfg.retry_ms);
}
