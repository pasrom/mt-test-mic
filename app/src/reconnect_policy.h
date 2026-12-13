/*
 * SPDX-License-Identifier: Apache-2.0
 */

/* Reconnect policy: when and how often the bonded peer is paged.
 *
 * The decisions only, without Bluetooth calls, so that they can be tested on
 * their own. The caller (main.c) owns the links and the timers, reports what
 * happened and schedules what the functions here return.
 */

#ifndef MT_TEST_MIC_RECONNECT_POLICY_H_
#define MT_TEST_MIC_RECONNECT_POLICY_H_

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/bluetooth/hci_types.h>

/* Why the bonded peer is paged, which sets how often. */
enum rc_page_mode {
	/* Not paged. */
	RC_PAGE_NONE,
	/* After a boot or a lost link: the peer did not choose to be without us. */
	RC_PAGE_FAST,
	/* After the peer closed the link or refused us: seldom, but not never. */
	RC_PAGE_SLOW,
	/* The peer does not take the link key: rarely, because each try may
	 * cost its user a dialog. Not never, because a peer that was asleep
	 * and a link that broke during the authentication look the same.
	 */
	RC_PAGE_AUTH,
};

struct rc_config {
	/* First and longest pause between pages after a boot or a lost link. */
	uint32_t retry_ms;
	uint32_t retry_max_ms;
	/* The same after the peer closed the link. */
	uint32_t slow_retry_ms;
	uint32_t slow_retry_max_ms;
	/* Failed authentications in a row before the paging gets rare. */
	uint8_t auth_failures;
	/* Pause in rare paging: after unanswered authentications, and after
	 * the peer said the key is missing.
	 */
	uint32_t auth_retry_ms;
	uint32_t auth_refused_retry_ms;
	/* Time the peer is given to act itself. */
	uint32_t peer_grace_ms;
	/* Time for SDP, the HFP connect, or an authentication on a link. */
	uint32_t step_timeout_ms;
};

struct rc_policy {
	const struct rc_config *cfg;
	enum rc_page_mode page_mode;
	/* Pause before the next page, and before the next try on a link that is up. */
	uint32_t backoff_ms;
	uint32_t step_backoff_ms;
	/* Authentications in a row that failed. From cfg->auth_failures on the
	 * peer is taken not to have our link key, until it authenticates,
	 * pairs or opens an SLC.
	 */
	uint8_t auth_failures;
	/* The peer said so itself (key missing, authentication failure). */
	bool auth_refused;
	/* About the ACL that is up: we paged it, an authentication failed on
	 * it, we closed it.
	 */
	bool link_outgoing;
	bool link_auth_failed;
	bool link_closed_by_us;
};

/* The reason used for a link end the state check makes up for: the real one
 * went with the lost event. To page a peer early that closed the link costs
 * less than to leave one alone for long that lost it.
 */
#define RC_REASON_MISSED BT_HCI_ERR_CONN_TIMEOUT

/* No action to schedule. */
#define RC_NONE (-1)

void rc_init(struct rc_policy *p, const struct rc_config *cfg);

/* A bond was found at boot: page soon, the link is lost for the peer too. */
void rc_boot_with_bond(struct rc_policy *p);

/* A first pairing stored a bond. */
void rc_bonded(struct rc_policy *p);

/* Pause before the next page in the current mode, RC_NONE when not paging. */
int64_t rc_page_retry(struct rc_policy *p);

/* Pause before the next SDP request or HFP connect on the link that is up:
 * at least the time the peer is given, longer with every try.
 */
uint32_t rc_step_backoff(struct rc_policy *p);

/* An ACL to the peer is up; outgoing when it is the result of our page. */
void rc_link_up(struct rc_policy *p, bool outgoing);

/* We are about to close the link that is up. */
void rc_link_closing(struct rc_policy *p);

/* The HCI reasons a link end is taken as a lost link for. */
bool rc_is_link_loss(uint8_t reason);

/* The ACL to the bonded peer is down. Sets the page mode; returns the pause
 * before the next page.
 */
uint32_t rc_link_down(struct rc_policy *p, uint8_t reason);

/* The peer authenticated or paired, or an SLC is up, which takes as much. */
void rc_auth_ok(struct rc_policy *p);

bool rc_auth_given_up(const struct rc_policy *p);

/* An authentication with the bonded peer failed. refused: the peer said the
 * key is missing or wrong. link_up: on the ACL that is up. page_pending: a
 * page of ours is out (its result will come). Returns the time until the next
 * action: on a link that is up the time the peer gets before it is closed,
 * otherwise the next page, or RC_NONE.
 */
int64_t rc_auth_failed(struct rc_policy *p, bool refused, bool link_up, bool page_pending);

/* The SLC to the bonded peer is up. */
void rc_slc_up(struct rc_policy *p);

/* Our page found a link to the peer that already exists. */
enum rc_page_result {
	/* No other link: the page is ours. */
	RC_PAGE_OURS,
	/* The peer's link is up: take it as an incoming link. */
	RC_PAGE_PEER_CONNECTED,
	/* The peer is setting up a link: leave it alone. */
	RC_PAGE_PEER_CONNECTING,
};

enum rc_page_result rc_page_result(bool connected, bool central);

/* An ACL came up while no bond is stored. */
enum rc_unbonded_up {
	/* No link of ours: this peer may be about to pair. */
	RC_UNBONDED_PAIR,
	/* Another peer holds the link slot: leave this one alone. */
	RC_UNBONDED_IGNORE,
	/* Our own page, started before "forget" and answered after it: take it
	 * as the link, so that its end is seen, and close it.
	 */
	RC_UNBONDED_TRACK_AND_CLOSE,
};

/* link_present: a link (or a page) is tracked; same_conn: it is this ACL. */
enum rc_unbonded_up rc_unbonded_up(bool link_present, bool same_conn);

/* State check: a difference is repaired only when two checks in a row find
 * it, because an event that is about to be queued shows up as one. Takes
 * what this check found and what the last one found for the first time;
 * returns what this one found for the first time.
 */
uint32_t rc_check_pending(uint32_t seen, uint32_t pending);

#endif /* MT_TEST_MIC_RECONNECT_POLICY_H_ */
