/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/sys/util.h>

#include "reconnect_policy.h"

void rc_init(struct rc_policy *p, const struct rc_config *cfg)
{
	*p = (struct rc_policy){
		.cfg = cfg,
		.page_mode = RC_PAGE_NONE,
		.backoff_ms = cfg->retry_ms,
	};
}

/* The pause starts over only when the reason for paging changes, and after an
 * SLC: a link that comes up and goes down without one keeps the pauses long.
 */
static void page_mode_set(struct rc_policy *p, enum rc_page_mode mode)
{
	if (mode == p->page_mode) {
		return;
	}

	p->page_mode = mode;
	p->backoff_ms = (mode == RC_PAGE_SLOW) ? p->cfg->slow_retry_ms : p->cfg->retry_ms;
}

void rc_boot_with_bond(struct rc_policy *p)
{
	page_mode_set(p, RC_PAGE_FAST);
}

void rc_bonded(struct rc_policy *p)
{
	p->page_mode = RC_PAGE_NONE;
	p->backoff_ms = p->cfg->retry_ms;
}

/* The pause doubles up to the cap, so a peer that is off or out of range is
 * not paged all the time. A page keeps the radio from page scanning, and
 * without the pauses the peer could hardly reach this device.
 */
static uint32_t page_backoff(struct rc_policy *p)
{
	uint32_t max_ms;
	uint32_t delay_ms;

	if (p->page_mode == RC_PAGE_AUTH) {
		/* Long from the start, and not doubled. */
		return p->auth_refused ? p->cfg->auth_refused_retry_ms : p->cfg->auth_retry_ms;
	}

	max_ms = (p->page_mode == RC_PAGE_SLOW) ? p->cfg->slow_retry_max_ms : p->cfg->retry_max_ms;
	delay_ms = MIN(p->backoff_ms, max_ms);
	p->backoff_ms = MIN(delay_ms * 2U, max_ms);

	return delay_ms;
}

int64_t rc_page_retry(struct rc_policy *p)
{
	if (p->page_mode == RC_PAGE_NONE) {
		return RC_NONE;
	}

	return page_backoff(p);
}

uint32_t rc_step_backoff(struct rc_policy *p)
{
	uint32_t delay_ms = MAX(p->cfg->peer_grace_ms, p->step_backoff_ms);

	p->step_backoff_ms = MIN(p->step_backoff_ms * 2U, p->cfg->retry_max_ms);

	return delay_ms;
}

void rc_link_up(struct rc_policy *p, bool outgoing)
{
	p->link_outgoing = outgoing;
	p->link_auth_failed = false;
	p->link_closed_by_us = false;
	p->step_backoff_ms = p->cfg->retry_ms;
}

void rc_link_closing(struct rc_policy *p)
{
	p->link_closed_by_us = true;
}

bool rc_is_link_loss(uint8_t reason)
{
	return reason == BT_HCI_ERR_CONN_TIMEOUT || reason == BT_HCI_ERR_LL_RESP_TIMEOUT;
}

bool rc_auth_given_up(const struct rc_policy *p)
{
	return p->auth_failures >= p->cfg->auth_failures;
}

uint32_t rc_link_down(struct rc_policy *p, uint8_t reason)
{
	enum rc_page_mode mode;

	if (rc_auth_given_up(p)) {
		/* However this link ended, also when the peer set it up and
		 * closed it without authenticating.
		 */
		mode = RC_PAGE_AUTH;
	} else if (p->link_auth_failed) {
		/* An authentication the peer left unanswered ends as a timeout
		 * too. That is not a lost link.
		 */
		mode = RC_PAGE_SLOW;
	} else if (rc_is_link_loss(reason)) {
		mode = RC_PAGE_FAST;
	} else if ((p->link_outgoing && !p->link_closed_by_us) || p->page_mode == RC_PAGE_NONE) {
		/* The peer closed a working link (an SLC stops the paging), or
		 * the one we had just set up: it does not want us now. Come
		 * back, but seldom.
		 */
		mode = RC_PAGE_SLOW;
	} else {
		/* A link of the peer's that came and went without an SLC, or
		 * one we gave up ourselves: go on as before it.
		 */
		mode = p->page_mode;
	}

	page_mode_set(p, mode);

	if (mode == RC_PAGE_FAST && rc_is_link_loss(reason)) {
		/* Leave the peer the time to come back by itself first. */
		return MAX(p->cfg->peer_grace_ms, page_backoff(p));
	}

	return page_backoff(p);
}

void rc_auth_ok(struct rc_policy *p)
{
	p->auth_failures = 0U;
	p->auth_refused = false;
	p->link_auth_failed = false;
	if (p->page_mode == RC_PAGE_AUTH) {
		/* Should this link end without an SLC, the peer closed it. */
		page_mode_set(p, RC_PAGE_SLOW);
	}
}

int64_t rc_auth_failed(struct rc_policy *p, bool refused, bool link_up, bool page_pending)
{
	bool no_link = !link_up && !page_pending;

	p->link_auth_failed = link_up;

	if (refused) {
		/* The peer says it has no such key. */
		p->auth_failures = p->cfg->auth_failures;
		p->auth_refused = true;
	} else if (p->auth_failures < p->cfg->auth_failures) {
		/* A peer that lost the key does not have to say so: it may just
		 * leave the authentication unanswered until the link times out.
		 * One such failure can be a bad link, several in a row are not.
		 */
		p->auth_failures++;
	}

	if (rc_auth_given_up(p)) {
		/* Each try may put a dialog in front of the peer's user, so the
		 * tries get rare. They do not end: a peer that was asleep and a
		 * link that broke during the authentication fail the same way,
		 * and then only a reset would bring the device back. The key
		 * stays: whoever uses the peer's address could have caused this
		 * as well.
		 */
		page_mode_set(p, RC_PAGE_AUTH);
	} else if (no_link) {
		page_mode_set(p, RC_PAGE_SLOW);
	}

	if (link_up) {
		/* Nothing more is started on this link. The peer gets the time
		 * to authenticate or pair on it, then the link is closed. This
		 * also replaces a retry that was planned before the failure.
		 */
		return p->cfg->step_timeout_ms;
	}

	if (no_link) {
		/* The link is already down and was taken for lost. */
		return rc_page_retry(p);
	}

	return RC_NONE;
}

void rc_slc_up(struct rc_policy *p)
{
	rc_auth_ok(p);
	rc_bonded(p);
}

enum rc_page_result rc_page_result(bool connected, bool central)
{
	if (connected) {
		/* No connected callback follows for a link that is already up. */
		return RC_PAGE_PEER_CONNECTED;
	}

	if (!central) {
		/* The link the peer is setting up. Taken for our page, it would be
		 * reported as outgoing when it comes up.
		 */
		return RC_PAGE_PEER_CONNECTING;
	}

	return RC_PAGE_OURS;
}

uint32_t rc_check_pending(uint32_t seen, uint32_t pending)
{
	/* What is new waits for the next look; what was pending is acted on now. */
	return seen & ~pending;
}

enum rc_unbonded_up rc_unbonded_up(bool link_present, bool same_conn)
{
	if (!link_present) {
		return RC_UNBONDED_PAIR;
	}
	return same_conn ? RC_UNBONDED_TRACK_AND_CLOSE : RC_UNBONDED_IGNORE;
}
