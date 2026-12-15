/* main.c - Application main entry point */

/*
 * Copyright (c) 2015-2016 Intel Corporation
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Modified from the Zephyr hands-free sample (samples/bluetooth/classic/handsfree). */

#include <zephyr/types.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/kernel.h>

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/classic/hfp_hf.h>
#include <zephyr/bluetooth/classic/classic.h>
#include <zephyr/bluetooth/classic/sdp.h>
#include <zephyr/settings/settings.h>

#include "voice.h"
#include "codec.h"
#include "app.h"
#include "codec_tone.h"

static struct bt_conn *active_sco_conn;
static uint8_t selected_codec_id = BT_HFP_HF_CODEC_CVSD;
/* What the current audio link carries, from its air mode and the codec it
 * was negotiated with, once the voice path took it; "down" without one and
 * "error" when the voice path refused an mSBC or CVSD link.
 */
static const char *sco_codec = "down";

#include "reconnect_policy.h"
#include "sco_codec.h"
#include "sco_fail.h"
#include "fw_id.h"
#if defined(CONFIG_APP_A2DP_SINK)
#include "a2dp_sink.h"
#endif
#if defined(CONFIG_APP_CLIP)
#include "uplink.h"
#endif

/* Reconnect to the bonded AG: page it, find its RFCOMM channel, open the SLC.
 *
 * The Bluetooth callbacks only queue events. One thread owns the state and
 * makes every blocking host call, so nothing here runs on the system work
 * queue, and a result that is reported while a call is still on its way back
 * is handled after that call returned. When and how often the peer is paged
 * is decided in reconnect_policy.c.
 *
 * The stored link key is never deleted here, only by the console command
 * "forget". What the peer says about the key cannot be told from what
 * somebody using the peer's address says, so a failed authentication only
 * makes the paging rare. A new pairing by the peer replaces the key.
 */
enum reconnect_evt_type {
	RECONNECT_EVT_ACL_UP,
	RECONNECT_EVT_ACL_FAILED,
	RECONNECT_EVT_ACL_DOWN,
	RECONNECT_EVT_SECURITY,
	RECONNECT_EVT_SLC_UP,
	RECONNECT_EVT_SLC_DOWN,
	RECONNECT_EVT_SDP_DONE,
	RECONNECT_EVT_FORGET,
	RECONNECT_EVT_STATUS,
};

struct reconnect_evt {
	uint8_t type;
	/* HCI status or reason, security error, or RFCOMM channel. */
	uint8_t code;
	bt_addr_t addr;
	/* Position among the HFP events (RECONNECT_EVT_SLC_UP and _DOWN), or
	 * the request tag of RECONNECT_EVT_FORGET and _STATUS (code: tagged).
	 */
	uint32_t seq;
	/* ACL (referenced in RECONNECT_EVT_ACL_UP only) or HFP HF object. */
	void *obj;
};

K_MSGQ_DEFINE(reconnect_q, sizeof(struct reconnect_evt), 16, 4);
static K_THREAD_STACK_DEFINE(reconnect_stack, CONFIG_APP_AUTO_RECONNECT_THREAD_STACK_SIZE);
static struct k_thread reconnect_thread_data;

/* Written by the Bluetooth callbacks, apart from the event queue. This is
 * what the reconnect thread checks its own state against, so that an event
 * the queue had no room for cannot leave that state wrong for good.
 */

/* An event was dropped: check the state when the thread next wakes up. */
static atomic_t reconnect_evt_lost;
/* The SDP request is with the SDP client, until its callback. */
static atomic_t sdp_busy;
/* The HF object whose SLC is up. */
static atomic_ptr_t hf_seen;
/* Counts the HFP connected and disconnected callbacks. */
static atomic_t hf_seq;

/* All of the state below belongs to the reconnect thread. */

static const struct rc_config rc_cfg = {
	.retry_ms = CONFIG_APP_AUTO_RECONNECT_RETRY_MS,
	.retry_max_ms = CONFIG_APP_AUTO_RECONNECT_RETRY_MAX_MS,
	.slow_retry_ms = CONFIG_APP_AUTO_RECONNECT_SLOW_RETRY_MS,
	.slow_retry_max_ms = CONFIG_APP_AUTO_RECONNECT_SLOW_RETRY_MAX_MS,
	.auth_failures = CONFIG_APP_AUTO_RECONNECT_AUTH_FAILURES,
	.auth_retry_ms = CONFIG_APP_AUTO_RECONNECT_AUTH_RETRY_MS,
	.auth_refused_retry_ms = CONFIG_APP_AUTO_RECONNECT_AUTH_REFUSED_RETRY_MS,
	.peer_grace_ms = CONFIG_APP_AUTO_RECONNECT_PEER_GRACE_MS,
	.step_timeout_ms = CONFIG_APP_AUTO_RECONNECT_STEP_TIMEOUT_MS,
};
static struct rc_policy pol;

/* The bonded peer, or without a bond the peer that is connected to pair. */
static bt_addr_t peer;
static bool have_bond;
/* ACL to the peer: being paged while !link_up, connected otherwise. */
static struct bt_conn *link;
static bool link_up;
/* A page of ours is out and its result has not been handled yet. */
static bool paging;
static struct bt_hfp_hf *slc_hf;
/* The HF object of our own connect, until it is connected or given up. */
static struct bt_hfp_hf *reconnect_hf;
/* hf_seq before that connect: older events are about an earlier object. */
static uint32_t reconnect_hf_mark;
/* Uptime of the next action, negative for none. */
static int64_t deadline = -1;
/* Uptime at which a pending SDP request or HFP connect is given up. */
static int64_t step_deadline = -1;
/* Uptime of the next check of the state against the host. */
static int64_t check_at;
/* The differences (CHECK_*) the last check found for the first time. Each is
 * acted on if the next check still finds it.
 */
static uint32_t check_pending;
/* The link was closed on purpose (forget, or our page answered after it);
 * the check closes it again while it stays up.
 */
static bool link_closing;

NET_BUF_POOL_DEFINE(sdp_discover_pool, 1, 512, CONFIG_BT_CONN_TX_USER_DATA_SIZE, NULL);

static const char *const page_mode_name[] = {
	[RC_PAGE_NONE] = "none",
	[RC_PAGE_FAST] = "fast",
	[RC_PAGE_SLOW] = "slow",
	[RC_PAGE_AUTH] = "rare",
};

static void reconnect_post(enum reconnect_evt_type type, uint8_t code, const bt_addr_t *addr,
			   uint32_t seq, void *obj)
{
	struct reconnect_evt evt = {
		.type = type,
		.code = code,
		.seq = seq,
		.obj = obj,
	};

	if (addr != NULL) {
		bt_addr_copy(&evt.addr, addr);
	}

	if (k_msgq_put(&reconnect_q, &evt, K_NO_WAIT) != 0) {
		printk("Reconnect: event %u dropped\n", type);
		if (type == RECONNECT_EVT_ACL_UP) {
			bt_conn_unref(obj);
		}
		atomic_set(&reconnect_evt_lost, 1);
	}
}

static void reconnect_in(uint32_t delay_ms)
{
	deadline = k_uptime_get() + delay_ms;
}

static void reconnect_step_started(void)
{
	step_deadline = k_uptime_get() + CONFIG_APP_AUTO_RECONNECT_STEP_TIMEOUT_MS;
}

static void reconnect_page_retry(void)
{
	int64_t delay_ms;

	if (!have_bond) {
		return;
	}

	delay_ms = rc_page_retry(&pol);
	if (delay_ms != RC_NONE) {
		printk("Reconnect: next page in %u ms\n", (uint32_t)delay_ms);
		reconnect_in((uint32_t)delay_ms);
	}
}

static void reconnect_link_drop(void)
{
	if (link != NULL) {
		bt_conn_unref(link);
		link = NULL;
	}
	link_up = false;
	link_closing = false;
}

/* Takes over the caller's reference to conn. */
static void reconnect_link_set(struct bt_conn *conn, bool outgoing)
{
	if (link == conn) {
		bt_conn_unref(conn);
	} else {
		reconnect_link_drop();
		link = conn;
	}
	link_up = true;
	link_closing = false;
	rc_link_up(&pol, outgoing);
}

static uint8_t sdp_discover_cb(struct bt_conn *conn, struct bt_sdp_client_result *result,
			       const struct bt_sdp_discover_params *params)
{
	uint16_t channel = 0;
	int err;

	ARG_UNUSED(params);

	if (result == NULL || result->resp_buf == NULL) {
		printk("Reconnect: no Hands-Free AG record\n");
	} else {
		err = bt_sdp_get_proto_param(result->resp_buf, BT_SDP_PROTO_RFCOMM, &channel);
		if (err != 0 || channel == 0 || channel > UINT8_MAX) {
			printk("Reconnect: no RFCOMM channel in the AG record (err %d)\n", err);
			channel = 0;
		}
	}

	/* Called once per request, also when the link goes down first. Cleared
	 * here and not by the event, which the queue may have no room for.
	 */
	atomic_clear(&sdp_busy);
	reconnect_post(RECONNECT_EVT_SDP_DONE, (uint8_t)channel, NULL, 0, conn);

	return BT_SDP_DISCOVER_UUID_STOP;
}

static struct bt_sdp_discover_params sdp_discover = {
	.type = BT_SDP_DISCOVER_SERVICE_SEARCH_ATTR,
	.func = sdp_discover_cb,
	.pool = &sdp_discover_pool,
	.uuid = BT_UUID_DECLARE_16(BT_SDP_HANDSFREE_AGW_SVCLASS),
};

/* The ACL is up but the SLC is not: look up the AG's RFCOMM channel. */
static void reconnect_sdp(void)
{
	int err;

	/* Checked again later: the peer may still open the SLC, or not answer. */
	reconnect_in(rc_step_backoff(&pol));

	if (!atomic_cas(&sdp_busy, 0, 1)) {
		/* The request is still linked in the SDP client's queue. */
		return;
	}

	err = bt_sdp_discover(link, &sdp_discover);
	if (err != 0) {
		atomic_clear(&sdp_busy);
	} else {
		reconnect_step_started();
	}
	printk("Reconnect: SDP discovery (err %d)\n", err);
}

struct reconnect_find {
	/* A link to the peer exists, in any state but disconnected. */
	bool found;
	/* The connected link to the peer, referenced. */
	struct bt_conn *connected;
};

static void reconnect_find_peer(struct bt_conn *conn, void *data)
{
	struct reconnect_find *find = data;
	struct bt_conn_info info;

	if (bt_conn_get_info(conn, &info) != 0 || info.type != BT_CONN_TYPE_BR ||
	    info.state == BT_CONN_STATE_DISCONNECTED) {
		return;
	}

	/* Without a bond any peer may be the one that is about to pair. */
	if (have_bond && !bt_addr_eq(info.br.dst, &peer)) {
		return;
	}

	find->found = true;
	if (info.state == BT_CONN_STATE_CONNECTED && find->connected == NULL) {
		find->connected = bt_conn_ref(conn);
	}
}

/* Finds a connected link to another peer than the bonded one. */
static void reconnect_find_foreign(struct bt_conn *conn, void *data)
{
	struct bt_conn **foreign = data;
	struct bt_conn_info info;

	if (*foreign != NULL || bt_conn_get_info(conn, &info) != 0) {
		return;
	}

	if (info.state == BT_CONN_STATE_CONNECTED && !bt_addr_eq(info.br.dst, &peer)) {
		*foreign = bt_conn_ref(conn);
	}
}

/* A link of another peer would hold the only connection object
 * (CONFIG_BT_MAX_CONN=1), and an audio link on it gets the tone: close it.
 */
static void reconnect_close_foreign(struct bt_conn *conn)
{
	int err = bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);

	printk("Reconnect: closing the link of a peer that is not bonded (err %d)\n", err);
}

/* Close a link we no longer want and keep closing it: if the disconnect is
 * refused or lost, the state check finds the link still up and calls this
 * again.
 */
static void reconnect_link_close_again(const char *why)
{
	int err = bt_conn_disconnect(link, BT_HCI_ERR_REMOTE_USER_TERM_CONN);

	link_closing = true;
	printk("Reconnect: closing the link (%s): err %d\n", why, err);
}

static void reconnect_page(void)
{
	struct reconnect_find find = {0};
	struct bt_conn_info info;
	struct bt_conn *conn;

	/* bt_conn_create_br() hands back a link to the peer that already exists,
	 * also one the peer is setting up right now. That is not a page of ours:
	 * leave it alone, its result is reported like any incoming link.
	 */
	bt_conn_foreach(BT_CONN_TYPE_BR, reconnect_find_peer, &find);
	if (find.connected != NULL) {
		bt_conn_unref(find.connected);
	}
	if (find.found) {
		printk("Reconnect: the peer is connecting, not paging\n");
		reconnect_in(CONFIG_APP_AUTO_RECONNECT_PEER_GRACE_MS);
		return;
	}

	conn = bt_conn_create_br(&peer, BT_BR_CONN_PARAM_DEFAULT);
	if (conn == NULL) {
		printk("Reconnect: paging failed to start\n");
		reconnect_page_retry();
		return;
	}

	/* The peer may have got in between the check and the call. */
	if (bt_conn_get_info(conn, &info) == 0) {
		switch (rc_page_result(info.state == BT_CONN_STATE_CONNECTED,
				       info.role == BT_CONN_ROLE_CENTRAL)) {
		case RC_PAGE_PEER_CONNECTED:
			printk("Reconnect: the peer connected first\n");
			reconnect_link_set(conn, false);
			reconnect_in(CONFIG_APP_AUTO_RECONNECT_PEER_GRACE_MS);
			return;
		case RC_PAGE_PEER_CONNECTING:
			printk("Reconnect: the peer is connecting, not paging\n");
			bt_conn_unref(conn);
			reconnect_in(CONFIG_APP_AUTO_RECONNECT_PEER_GRACE_MS);
			return;
		case RC_PAGE_OURS:
			break;
		}
	}

	/* Released when the result is handled or the link goes down. */
	link = conn;
	paging = true;
	printk("Reconnect: paging the bonded peer\n");
}

static int reconnect_link_close(void)
{
	rc_link_closing(&pol);

	return bt_conn_disconnect(link, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
}

static void reconnect_timeout(void)
{
	if (!have_bond || slc_hf != NULL) {
		return;
	}

	if (link_up) {
		if (pol.link_auth_failed) {
			/* The peer keeps the link and neither authenticated nor
			 * paired on it. Close it, so that the paging goes on.
			 */
			int err = reconnect_link_close();

			printk("Reconnect: closing the link the authentication failed on "
			       "(err %d)\n", err);
			if (err != 0) {
				reconnect_in(CONFIG_APP_AUTO_RECONNECT_STEP_TIMEOUT_MS);
			}
		} else if (reconnect_hf == NULL) {
			reconnect_sdp();
		}
		/* else: the connect is under way; it reports its end, or the
		 * step timeout closes the link.
		 */
	} else if (link == NULL && pol.page_mode != RC_PAGE_NONE) {
		reconnect_page();
	}
}

/* An SDP request or an HFP connect of ours got no answer. Neither can be
 * taken back while it is with the host, so close the link: that ends both,
 * and the peer is paged again as after any link that did not get to an SLC.
 */
static void reconnect_step_timeout(void)
{
	int err;

	if (!link_up || (atomic_get(&sdp_busy) == 0 && reconnect_hf == NULL)) {
		return;
	}

	err = reconnect_link_close();
	printk("Reconnect: %s unanswered, closing the link (err %d)\n",
	       (reconnect_hf != NULL) ? "HFP connect" : "SDP discovery", err);
	if (err != 0) {
		/* Still up: try again, unless its end is reported first. */
		reconnect_step_started();
	}
}

static void reconnect_acl_up(struct bt_conn *conn, const bt_addr_t *addr)
{
	bool outgoing;

	if (!have_bond) {
		switch (rc_unbonded_up(link != NULL, conn == link)) {
		case RC_UNBONDED_IGNORE:
			printk("ACL connected, ignored: another peer is pairing\n");
			bt_conn_unref(conn);
			return;
		case RC_UNBONDED_TRACK_AND_CLOSE:
			/* Our page answered after "forget": its end must be seen,
			 * so it becomes the link, and then it is closed.
			 */
			printk("ACL connected: our page from before forget, closing it\n");
			paging = false;
			reconnect_link_set(conn, false);
			reconnect_link_close_again("our page from before forget");
			return;
		case RC_UNBONDED_PAIR:
			break;
		}

		/* Nobody to reconnect to yet: this peer may be about to pair. */
		printk("ACL connected (incoming, no bond)\n");
		bt_addr_copy(&peer, addr);
		reconnect_link_set(conn, false);
		return;
	}

	if (!bt_addr_eq(addr, &peer)) {
		printk("ACL connected: not the bonded peer\n");
		reconnect_close_foreign(conn);
		bt_conn_unref(conn);
		return;
	}

	outgoing = paging;
	paging = false;
	/* Why the peer was being paged is kept: it decides, together with how
	 * this link ends, whether and how soon the peer is paged again.
	 */
	reconnect_link_set(conn, outgoing);

	printk("ACL connected (%s)\n", outgoing ? "outgoing" : "incoming");

	if (outgoing) {
		reconnect_sdp();
	} else {
		/* The peer is at work (pairing, or its own reconnect): leave it
		 * the time to open the SLC itself.
		 */
		reconnect_in(CONFIG_APP_AUTO_RECONNECT_PEER_GRACE_MS);
	}
}

static void reconnect_acl_failed(const bt_addr_t *addr, uint8_t err)
{
	if (!paging || !bt_addr_eq(addr, &peer)) {
		return;
	}

	printk("ACL connect failed 0x%02x\n", err);
	paging = false;
	reconnect_link_drop();
	reconnect_page_retry();
}

static void reconnect_acl_down(struct bt_conn *conn, const bt_addr_t *addr, uint8_t reason)
{
	uint32_t delay_ms;

	if (conn != link || !link_up || !bt_addr_eq(addr, &peer)) {
		return;
	}

	printk("ACL disconnected 0x%02x\n", reason);
	reconnect_link_drop();
	slc_hf = NULL;
	reconnect_hf = NULL;
	deadline = -1;
	step_deadline = -1;

	if (!have_bond) {
		return;
	}

	delay_ms = rc_link_down(&pol, reason);
	printk("Reconnect: link %s, %s paging, next page in %u ms\n",
	       rc_is_link_loss(reason) ? "lost" : "closed", page_mode_name[pol.page_mode],
	       delay_ms);
	reconnect_in(delay_ms);
}

static void reconnect_bonded(const bt_addr_t *addr)
{
	if (have_bond || !bt_br_bond_exists(addr)) {
		return;
	}

	printk("Reconnect: bonded\n");
	bt_addr_copy(&peer, addr);
	have_bond = true;
	/* A link that a pairing ran on is wanted now, even if it was being
	 * closed (a disconnect after "forget" that the controller refused).
	 */
	link_closing = false;
	rc_bonded(&pol);
}

static void reconnect_security(const bt_addr_t *addr, enum bt_security_err err)
{
	int64_t delay_ms;

	if (!bt_addr_eq(addr, &peer)) {
		return;
	}

	if (err == BT_SECURITY_ERR_SUCCESS) {
		/* Nothing was started on a link the authentication failed on. */
		bool resume = pol.link_auth_failed;

		rc_auth_ok(&pol);
		if (!have_bond && link_up) {
			reconnect_bonded(addr);
			resume = have_bond;
		}
		if (resume && link_up && slc_hf == NULL) {
			reconnect_in(CONFIG_APP_AUTO_RECONNECT_PEER_GRACE_MS);
		}
		return;
	}

	printk("Security failed (err %d)\n", err);

	if (!have_bond) {
		return;
	}

	delay_ms = rc_auth_failed(&pol,
				  err == BT_SECURITY_ERR_PIN_OR_KEY_MISSING ||
					  err == BT_SECURITY_ERR_AUTH_FAIL,
				  link_up, link != NULL && !link_up);

	if (rc_auth_given_up(&pol)) {
		printk("Reconnect: the peer does not take the link key. Keeping it, "
		       "paging every %u s\n",
		       (pol.auth_refused ? CONFIG_APP_AUTO_RECONNECT_AUTH_REFUSED_RETRY_MS
					 : CONFIG_APP_AUTO_RECONNECT_AUTH_RETRY_MS) / 1000U);
	} else {
		printk("Reconnect: authentication unanswered (%u of %u)\n", pol.auth_failures,
		       CONFIG_APP_AUTO_RECONNECT_AUTH_FAILURES);
	}

	if (delay_ms != RC_NONE) {
		reconnect_in((uint32_t)delay_ms);
	}
}

static void reconnect_slc_up(struct bt_hfp_hf *hf, const bt_addr_t *addr)
{
	if (!have_bond && link_up && bt_addr_eq(addr, &peer)) {
		/* First pairing: remember the peer for the next link loss. */
		reconnect_bonded(addr);
	}

	if (!have_bond || !link_up || !bt_addr_eq(addr, &peer)) {
		return;
	}

	/* Also when the security event was lost: the peer opens no SLC
	 * without having authenticated.
	 */
	rc_slc_up(&pol);
	slc_hf = hf;
	reconnect_hf = NULL;
	deadline = -1;
	step_deadline = -1;
}

static void reconnect_slc_down(struct bt_hfp_hf *hf, uint32_t seq)
{
	if (hf == slc_hf) {
		/* Closed by the peer: not reopened behind its back. A link
		 * loss is reported on the ACL.
		 */
		slc_hf = NULL;
	} else if (hf == reconnect_hf && (int32_t)(seq - reconnect_hf_mark) > 0) {
		/* Our connect did not get through: try again later, if the
		 * link stays up. The HF objects come from a pool, so the
		 * address alone could be an earlier connection's; an event
		 * from before our connect is about one of those.
		 */
		reconnect_hf = NULL;
		step_deadline = -1;
		if (link_up && have_bond && !pol.link_auth_failed) {
			reconnect_in(rc_step_backoff(&pol));
		}
	}
}

static void reconnect_sdp_done(struct bt_conn *conn, uint8_t channel)
{
	int err;

	if (conn != link || !link_up || slc_hf != NULL || reconnect_hf != NULL) {
		return;
	}

	step_deadline = -1;

	if (channel == 0 || pol.link_auth_failed) {
		return;
	}

	/* Left open: an SLC of the peer's on this link that ends between the
	 * next two lines frees its HF object for our connect and is numbered
	 * after the mark, so it reads as the end of our connect. The connect
	 * is then tried again while it is under way, and the step timeout no
	 * longer covers it.
	 */
	reconnect_hf_mark = (uint32_t)atomic_get(&hf_seq);
	err = bt_hfp_hf_connect(link, &reconnect_hf, channel);
	printk("Reconnect: HFP connect on channel %u (err %d)\n", channel, err);
	if (err != 0) {
		reconnect_hf = NULL;
	} else {
		reconnect_step_started();
	}
}

/* Console "forget": delete the bond, stop paging, wait for a new pairing.
 * The host closes a link or a page to the bonded peer as it deletes the key;
 * the ends that are reported then find no bond and start nothing.
 */
/* "req=#<tag> " for an answer to a tagged request, or nothing. */
static void req_str(const struct reconnect_evt *evt, char buf[16])
{
	buf[0] = '\0';
	if (evt->code != 0U) {
		(void)snprintk(buf, 16, "req=#%08x ", evt->seq);
	}
}

static void reconnect_forget(const struct reconnect_evt *evt)
{
	char req[16];
	int err;

	if (link != NULL) {
		/* Our page: cancel it; its failure is reported as usual. A link
		 * that is up, bonded or not, is closed; its end is reported as
		 * usual too. bt_br_unpair() alone closes only bonded ones.
		 */
		reconnect_link_close_again("forget");
	}

	err = bt_br_unpair(NULL);
	have_bond = false;
	rc_init(&pol, &rc_cfg);
	deadline = -1;
	step_deadline = -1;
	req_str(evt, req);
	printk("forget: %sbond deleted (err %d), waiting for a pairing\n", req, err);
}

/* Fields of the optional parts, appended to the status line so that the
 * console prints one line, which the scripts can read as a whole.
 */
static void status_extra(char *buf, size_t size)
{
	buf[0] = '\0';
#if defined(CONFIG_APP_A2DP_SINK)
	a2dp_sink_status(buf + strlen(buf), size - strlen(buf));
#endif
#if defined(CONFIG_APP_CLIP)
	uplink_status(buf + strlen(buf), size - strlen(buf));
#endif
}

/* Audio links seen since boot and the last step that failed on one. Set by
 * the HFP callbacks, read by "status" as one copy under the scheduler lock.
 */
static struct sco_fail sco_fail;

static void reconnect_status(const struct reconnect_evt *evt)
{
	struct voice_tx_stats tx;
	struct tone_cfg tone;
	struct sco_fail fails;
	char fail[48];
	char fail_link[24];
	char last_link[24];
	char addr[BT_ADDR_STR_LEN];
	char req[16];
	char extra[256];

	req_str(evt, req);
	codec_tone_get(&tone);
	voice_tx_stats(&tx);
	/* One copy, so that the count and the failure agree: the Bluetooth
	 * callbacks that write sco_fail run in threads that could preempt
	 * this one in the middle of the copy. The scheduler lock keeps them
	 * out only on a single CPU (CONFIG_SMP unset, as on this board);
	 * under SMP this would need a spinlock shared with the writers.
	 */
	k_sched_lock();
	fails = sco_fail;
	k_sched_unlock();
	(void)sco_fail_str(&fails, fail, sizeof(fail));
	(void)sco_link_str(&fails.link, last_link, sizeof(last_link));
	(void)sco_link_str(&fails.fail_link, fail_link, sizeof(fail_link));
	status_extra(extra, sizeof(extra));
	bt_addr_to_str(&peer, addr, sizeof(addr));
	printk("status: %sbond=%s peer=%s link=%s slc=%s page=%s auth_failures=%u "
	       "sco=%s rate=%u tone=%u amp=%u mute=%u gap=%u tx=%u fill=%u nobuf=%u tx_err=%u "
	       "sco_seen=%u sco_link=%s voice_fail=%s fail_link=%s%s ver=%s fw=%s\n",
	       req, have_bond ? "yes" : "no", have_bond ? addr : "-",
	       link_up ? "up" : (link != NULL ? "paging" : "down"), slc_hf != NULL ? "up" : "down",
	       page_mode_name[pol.page_mode], pol.auth_failures,
	       sco_codec,
	       codec_tone_rate(), tone.freq_hz, tone.amplitude, tone.muted ? 1U : 0U,
	       k_uptime_get() < tone.gap_until_ms ? 1U : 0U, tx.sent, tx.fill, tx.nobuf, tx.err,
	       fails.seen, last_link, fail, fail_link, extra, FW_VER, FW_ID);
}

/* What the state check can find. */
#define CHECK_LINK_ENDED   BIT(0)
#define CHECK_PAGE_ENDED   BIT(1)
#define CHECK_LINK_STARTED BIT(2)
#define CHECK_BONDED       BIT(3)
#define CHECK_SLC_ENDED    BIT(4)
#define CHECK_SLC_STARTED  BIT(5)
#define CHECK_FOREIGN_LINK BIT(6)
#define CHECK_STILL_OPEN   BIT(7)

/* Compare the state with what the host and the callbacks say, and repair it
 * as the missing event would have. Runs when the queue is empty: every
 * APP_AUTO_RECONNECT_CHECK_MS, and at once if the thread wakes up after an
 * event was dropped. A difference is acted on only when two checks
 * APP_AUTO_RECONNECT_RECHECK_MS apart both find it (rc_check_pending()).
 * Returns the differences found; those in act are repaired.
 */
static uint32_t reconnect_check(uint32_t act)
{
	struct reconnect_find find = {0};
	struct bt_conn_info info;
	struct bt_hfp_hf *hf;
	uint32_t differs = 0U;

	if (link != NULL) {
		if (bt_conn_get_info(link, &info) != 0) {
			info.state = BT_CONN_STATE_DISCONNECTED;
		}

		if (info.state == BT_CONN_STATE_DISCONNECTED && link_up) {
			differs |= CHECK_LINK_ENDED;
			if ((act & CHECK_LINK_ENDED) != 0U) {
				printk("Reconnect: missed the end of the link\n");
				reconnect_acl_down(link, &peer, RC_REASON_MISSED);
			}
		} else if (info.state == BT_CONN_STATE_DISCONNECTED) {
			differs |= CHECK_PAGE_ENDED;
			if ((act & CHECK_PAGE_ENDED) != 0U) {
				printk("Reconnect: missed the end of the page\n");
				paging = true;
				reconnect_acl_failed(&peer, BT_HCI_ERR_UNSPECIFIED);
			}
		} else if (info.state == BT_CONN_STATE_CONNECTED && !link_up) {
			differs |= CHECK_LINK_STARTED;
			if ((act & CHECK_LINK_STARTED) != 0U) {
				printk("Reconnect: missed the start of the link\n");
				reconnect_acl_up(bt_conn_ref(link), &peer);
			}
		} else if (info.state == BT_CONN_STATE_CONNECTED && link_closing) {
			differs |= CHECK_STILL_OPEN;
			if ((act & CHECK_STILL_OPEN) != 0U) {
				reconnect_link_close_again("still up");
			}
		}
	} else {
		bt_conn_foreach(BT_CONN_TYPE_BR, reconnect_find_peer, &find);
		if (find.connected != NULL) {
			differs |= CHECK_LINK_STARTED;
			if ((act & CHECK_LINK_STARTED) != 0U &&
			    bt_conn_get_info(find.connected, &info) == 0) {
				bt_addr_t addr;

				printk("Reconnect: missed the start of the link\n");
				bt_addr_copy(&addr, info.br.dst);
				/* Hands the reference over. */
				reconnect_acl_up(find.connected, &addr);
			} else {
				bt_conn_unref(find.connected);
			}
		}
	}

	if (link == NULL && have_bond) {
		struct bt_conn *foreign = NULL;

		/* Still there after it was closed, or its close was missed. */
		bt_conn_foreach(BT_CONN_TYPE_BR, reconnect_find_foreign, &foreign);
		if (foreign != NULL) {
			differs |= CHECK_FOREIGN_LINK;
			if ((act & CHECK_FOREIGN_LINK) != 0U) {
				reconnect_close_foreign(foreign);
			}
			bt_conn_unref(foreign);
		}
	}

	if (!link_up) {
		return differs;
	}

	if (!have_bond) {
		if (bt_br_bond_exists(&peer)) {
			differs |= CHECK_BONDED;
			if ((act & CHECK_BONDED) != 0U) {
				reconnect_bonded(&peer);
				if (slc_hf == NULL) {
					reconnect_in(CONFIG_APP_AUTO_RECONNECT_PEER_GRACE_MS);
				}
			}
		}

		return differs;
	}

	hf = atomic_ptr_get(&hf_seen);
	if (slc_hf != NULL && hf != slc_hf) {
		differs |= CHECK_SLC_ENDED;
		if ((act & CHECK_SLC_ENDED) != 0U) {
			printk("Reconnect: missed the end of the SLC\n");
			slc_hf = NULL;
		}
	}
	if (slc_hf == NULL && hf != NULL) {
		differs |= CHECK_SLC_STARTED;
		if ((act & CHECK_SLC_STARTED) != 0U) {
			printk("Reconnect: missed the start of the SLC\n");
			reconnect_slc_up(hf, &peer);
		}
	}

	return differs;
}

static void reconnect_dispatch(const struct reconnect_evt *evt)
{
	switch (evt->type) {
	case RECONNECT_EVT_ACL_UP:
		reconnect_acl_up(evt->obj, &evt->addr);
		break;
	case RECONNECT_EVT_ACL_FAILED:
		reconnect_acl_failed(&evt->addr, evt->code);
		break;
	case RECONNECT_EVT_ACL_DOWN:
		reconnect_acl_down(evt->obj, &evt->addr, evt->code);
		break;
	case RECONNECT_EVT_SECURITY:
		reconnect_security(&evt->addr, (enum bt_security_err)evt->code);
		break;
	case RECONNECT_EVT_SLC_UP:
		reconnect_slc_up(evt->obj, &evt->addr);
		break;
	case RECONNECT_EVT_SLC_DOWN:
		reconnect_slc_down(evt->obj, evt->seq);
		break;
	case RECONNECT_EVT_SDP_DONE:
		reconnect_sdp_done(evt->obj, evt->code);
		break;
	case RECONNECT_EVT_FORGET:
		reconnect_forget(evt);
		break;
	case RECONNECT_EVT_STATUS:
		reconnect_status(evt);
		break;
	default:
		break;
	}
}

static void reconnect_thread(void *p1, void *p2, void *p3)
{
	struct reconnect_evt evt;

	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	check_at = k_uptime_get() + CONFIG_APP_AUTO_RECONNECT_CHECK_MS;

	while (true) {
		int64_t now = k_uptime_get();
		int64_t next = check_at;

		if (deadline >= 0) {
			next = MIN(next, deadline);
		}
		if (step_deadline >= 0) {
			next = MIN(next, step_deadline);
		}

		if (k_msgq_get(&reconnect_q, &evt, (next > now) ? K_MSEC(next - now) : K_NO_WAIT) ==
		    0) {
			reconnect_dispatch(&evt);
			continue;
		}

		/* The queue is empty. */
		now = k_uptime_get();

		if (atomic_clear(&reconnect_evt_lost) != 0 && check_pending == 0U) {
			/* Look now. A second look that is due keeps its time;
			 * what this event left behind is new to it and waits
			 * for the look after.
			 */
			check_at = now;
		}

		if (now >= check_at) {
			uint32_t seen = reconnect_check(check_pending);

			check_pending = rc_check_pending(seen, check_pending);
			check_at = now + ((check_pending != 0U)
						  ? CONFIG_APP_AUTO_RECONNECT_RECHECK_MS
						  : CONFIG_APP_AUTO_RECONNECT_CHECK_MS);
		}

		if (step_deadline >= 0 && now >= step_deadline) {
			step_deadline = -1;
			reconnect_step_timeout();
		}

		if (deadline >= 0 && now >= deadline) {
			deadline = -1;
			reconnect_timeout();
		}
	}
}

static void acl_connected(struct bt_conn *conn, uint8_t err)
{
	struct bt_conn_info info;

	if (bt_conn_get_info(conn, &info) != 0 || info.type != BT_CONN_TYPE_BR) {
		return;
	}

	if (err != 0) {
		reconnect_post(RECONNECT_EVT_ACL_FAILED, err, info.br.dst, 0, NULL);
	} else {
		reconnect_post(RECONNECT_EVT_ACL_UP, 0, info.br.dst, 0, bt_conn_ref(conn));
	}
}

static void acl_disconnected(struct bt_conn *conn, uint8_t reason)
{
	struct bt_conn_info info;

	if (bt_conn_get_info(conn, &info) != 0 || info.type != BT_CONN_TYPE_BR) {
		return;
	}

	reconnect_post(RECONNECT_EVT_ACL_DOWN, reason, info.br.dst, 0, conn);
}

static void acl_security_changed(struct bt_conn *conn, bt_security_t level,
				 enum bt_security_err err)
{
	struct bt_conn_info info;

	ARG_UNUSED(level);

	if (bt_conn_get_info(conn, &info) != 0 || info.type != BT_CONN_TYPE_BR) {
		return;
	}

	reconnect_post(RECONNECT_EVT_SECURITY, (uint8_t)err, info.br.dst, 0, NULL);
}

BT_CONN_CB_DEFINE(acl_callbacks) = {
	.connected = acl_connected,
	.disconnected = acl_disconnected,
	.security_changed = acl_security_changed,
};

static void bond_found(const struct bt_br_bond_info *info, void *user_data)
{
	ARG_UNUSED(user_data);

	if (!have_bond) {
		bt_addr_copy(&peer, &info->addr);
		have_bond = true;
	} else if (!bt_addr_eq(&peer, &info->addr)) {
		printk("Reconnect: more than one bond stored, using the first\n");
	}
}

static void reconnect_start(void)
{
	rc_init(&pol, &rc_cfg);

	bt_br_foreach_bond(bond_found, NULL);
	if (have_bond) {
		/* After a reset the link is lost for the peer too. */
		printk("Reconnect: bond found, connecting\n");
		rc_boot_with_bond(&pol);
		reconnect_in(CONFIG_APP_AUTO_RECONNECT_BOOT_DELAY_MS);
	} else {
		printk("Reconnect: no bond stored, waiting for a pairing\n");
	}

	k_thread_create(&reconnect_thread_data, reconnect_stack,
			K_THREAD_STACK_SIZEOF(reconnect_stack), reconnect_thread, NULL, NULL, NULL,
			CONFIG_APP_AUTO_RECONNECT_THREAD_PRIO, 0, K_NO_WAIT);
	k_thread_name_set(&reconnect_thread_data, "reconnect");
}

/* Unlike the Bluetooth callbacks, the console thread may wait for room. */
/* For the console: code says whether the request was tagged, seq is the tag. */
static void reconnect_post_wait(enum reconnect_evt_type type, bool tagged, uint32_t tag)
{
	struct reconnect_evt evt = {.type = type, .code = tagged ? 1U : 0U, .seq = tag};

	(void)k_msgq_put(&reconnect_q, &evt, K_FOREVER);
}

void app_forget(bool tagged, uint32_t tag)
{
	reconnect_post_wait(RECONNECT_EVT_FORGET, tagged, tag);
}

void app_status(bool tagged, uint32_t tag)
{
	reconnect_post_wait(RECONNECT_EVT_STATUS, tagged, tag);
}

const char *app_sco_codec(void)
{
	return sco_codec;
}

BUILD_ASSERT(SCO_AIR_CVSD == BT_HCI_CODING_FORMAT_CVSD);
BUILD_ASSERT(SCO_AIR_TRANSPARENT == BT_HCI_CODING_FORMAT_TRANSPARENT);
BUILD_ASSERT(SCO_CODEC_MSBC == BT_HFP_HF_CODEC_MSBC);
BUILD_ASSERT(SCO_CODEC_LC3_SWB == BT_HFP_HF_CODEC_LC3_SWB);

static void hf_connected(struct bt_conn *conn, struct bt_hfp_hf *hf)
{
	printk("HFP HF Connected!\n");
	atomic_ptr_set(&hf_seen, hf);
	reconnect_post(RECONNECT_EVT_SLC_UP, 0, bt_conn_get_dst_br(conn),
		       (uint32_t)atomic_inc(&hf_seq) + 1U, hf);
}

static void hf_disconnected(struct bt_hfp_hf *hf)
{
	printk("HFP HF Disconnected!\n");
	(void)atomic_ptr_cas(&hf_seen, hf, NULL);
	reconnect_post(RECONNECT_EVT_SLC_DOWN, 0, NULL, (uint32_t)atomic_inc(&hf_seq) + 1U, hf);
}

static void voice_rx_cb(const uint8_t *data, uint32_t len)
{
	int err;

	if (active_sco_conn == NULL) {
		return;
	}

	err = codec_tx(data, len);
	if (err != 0) {
		printk("Failed to transmit VOICE data: %d\n", err);
	}
}

static void codec_rx_cb(const uint8_t *data, uint32_t len)
{
	int err;

	if (active_sco_conn == NULL) {
		return;
	}

	err = voice_tx(data, len);
	if (err != 0) {
		printk("Failed to transmit Codec data: %d\n", err);
	}
}

static void hf_sco_connected(struct bt_hfp_hf *hf, struct bt_conn *sco_conn)
{
	struct bt_conn_info info;
	int err;

	printk("HF SCO connected\n");
	active_sco_conn = bt_conn_ref(sco_conn);
	sco_fail_seen(&sco_fail);

	err = bt_conn_get_info(sco_conn, &info);
	if (err != 0) {
		sco_fail_set(&sco_fail, "info", NULL, err);
		sco_codec = "other";
		printk("Failed to get sco conn %p info\n", sco_conn);
		return;
	}
	sco_fail_link(&sco_fail, info.sco.link_type != BT_HCI_SCO, info.sco.interval,
		      info.sco.mtu);

	printk("SCO air mode %u\n", info.sco.air_mode);

	err = voice_init(sco_conn, info.sco.air_mode, selected_codec_id);
	sco_codec = sco_codec_after_init(sco_codec_of(info.sco.air_mode, selected_codec_id), err);
	if (err != 0) {
		sco_fail_set(&sco_fail, "voice_init", voice_init_failed_step(), err);
		printk("Failed to initialize VOICE for air mode %u\n", info.sco.air_mode);
		return;
	}

	err = codec_init(info.sco.air_mode);
	if (err != 0) {
		sco_fail_set(&sco_fail, "codec_init", NULL, err);
		sco_codec = sco_codec_after_init(sco_codec, err);
		printk("Failed to initialize CODEC for air mode %u\n", info.sco.air_mode);
		return;
	}

	err = voice_rx_start(voice_rx_cb);
	if (err != 0) {
		sco_fail_set(&sco_fail, "voice_start", NULL, err);
		sco_codec = sco_codec_after_init(sco_codec, err);
		printk("Failed to start VOICE\n");
		return;
	}

	err = codec_rx_start(codec_rx_cb);
	if (err != 0) {
		sco_fail_set(&sco_fail, "codec_start", NULL, err);
		sco_codec = sco_codec_after_init(sco_codec, err);
		printk("Failed to start CODEC\n");
		return;
	}
}

static void hf_sco_disconnected(struct bt_conn *sco_conn, uint8_t reason)
{
	int err;

	if (active_sco_conn != sco_conn) {
		return;
	}

	bt_conn_drop(&active_sco_conn);
	sco_codec = "down";

	err = voice_rx_stop();
	if (err != 0) {
		printk("Failed to stop VOICE\n");
	}

	err = codec_rx_stop();
	if (err != 0) {
		printk("Failed to stop CODEC\n");
	}

	err = codec_deinit();
	if (err != 0) {
		printk("Failed to deinit CODEC\n");
	}

	err = voice_deinit();
	if (err != 0) {
		printk("Failed to deinit VOICE\n");
	}

	printk("HF SCO disconnected\n");
}

static void hf_service(struct bt_hfp_hf *hf, uint32_t value)
{
	printk("Service indicator value: %u\n", value);
}

static void hf_outgoing(struct bt_hfp_hf *hf, struct bt_hfp_hf_call *call)
{
	printk("HF call %p outgoing\n", call);
}

static void hf_remote_ringing(struct bt_hfp_hf_call *call)
{
	printk("HF remote call %p start ringing\n", call);
}

static void hf_incoming(struct bt_hfp_hf *hf, struct bt_hfp_hf_call *call)
{
	printk("HF call %p incoming\n", call);
}

static void hf_incoming_held(struct bt_hfp_hf_call *call)
{
	printk("HF call %p is held\n", call);
}

static void hf_accept(struct bt_hfp_hf_call *call)
{
	printk("HF call %p accepted\n", call);
}

static void hf_reject(struct bt_hfp_hf_call *call)
{
	printk("HF call %p rejected\n", call);
}

static void hf_terminate(struct bt_hfp_hf_call *call)
{
	printk("HF call %p terminated\n", call);
}

static void hf_signal(struct bt_hfp_hf *hf, uint32_t value)
{
	printk("Signal indicator value: %u\n", value);
}

static void hf_roam(struct bt_hfp_hf *hf, uint32_t value)
{
	printk("Roaming indicator value: %u\n", value);
}

static void hf_battery(struct bt_hfp_hf *hf, uint32_t value)
{
	printk("Battery indicator value: %u\n", value);
}

static void hf_ring_indication(struct bt_hfp_hf_call *call)
{
	printk("HF call %p ring\n", call);
}

#if defined(CONFIG_BT_HFP_HF_CODEC_NEG)
static void hf_codec_negotiate(struct bt_hfp_hf *hf, uint8_t id)
{
	int err;

	printk("HF codec negotiate 0x%02x\n", id);

	if (id == BT_HFP_HF_CODEC_CVSD) {
		printk("HF codec negotiate CVSD\n");
	} else if (IS_ENABLED(CONFIG_BT_HFP_HF_CODEC_MSBC) && id == BT_HFP_HF_CODEC_MSBC) {
		printk("HF codec negotiate mSBC\n");
	} else if (IS_ENABLED(CONFIG_BT_HFP_HF_CODEC_LC3_SWB) && id == BT_HFP_HF_CODEC_LC3_SWB) {
		printk("HF codec negotiate LC3 SWB\n");
	} else {
		printk("HF codec negotiate unknown codec\n");
		return;
	}

	selected_codec_id = id;

	err = bt_hfp_hf_select_codec(hf, id);
	if (err != 0) {
		printk("Failed to send codec id: %d\n", err);
	}
}
#endif /* defined(CONFIG_BT_HFP_HF_CODEC_NEG) */

static struct bt_hfp_hf_cb hf_cb = {
	.connected = hf_connected,
	.disconnected = hf_disconnected,
	.sco_connected = hf_sco_connected,
	.sco_disconnected = hf_sco_disconnected,
	.service = hf_service,
	.outgoing = hf_outgoing,
	.remote_ringing = hf_remote_ringing,
	.incoming = hf_incoming,
	.incoming_held = hf_incoming_held,
	.accept = hf_accept,
	.reject = hf_reject,
	.terminate = hf_terminate,
	.signal = hf_signal,
	.roam = hf_roam,
	.battery = hf_battery,
	.ring_indication = hf_ring_indication,
#if defined(CONFIG_BT_HFP_HF_CODEC_NEG)
	.codec_negotiate = hf_codec_negotiate,
#endif /* defined(CONFIG_BT_HFP_HF_CODEC_NEG) */
};

static void bt_ready(int err)
{
	if (err) {
		printk("Bluetooth init failed (err %d)\n", err);
		return;
	}

	if (IS_ENABLED(CONFIG_SETTINGS)) {
		settings_load();
	}

	printk("Bluetooth initialized\n");

#if defined(CONFIG_APP_A2DP_SINK)
	err = a2dp_sink_init();
	if (err) {
		printk("A2DP sink init failed (err %d)\n", err);
	}
#endif

	err = bt_br_set_connectable(true, NULL);
	if (err) {
		printk("BR/EDR set/rest connectable failed (err %d)\n", err);
		return;
	}
	err = bt_br_set_discoverable(true, false);
	if (err) {
		printk("BR/EDR set discoverable failed (err %d)\n", err);
		return;
	}

	printk("BR/EDR set connectable and discoverable done\n");

	reconnect_start();
}

static void handsfree_enable(void)
{
	int err;

	err = bt_hfp_hf_register(&hf_cb);
	if (err < 0) {
		printk("HFP HF Registration failed (err %d)\n", err);
	}
}

int main(void)
{
	int err;

#if defined(CONFIG_APP_CLIP)
	(void)uplink_init();
#endif
	handsfree_enable();

	err = bt_enable(bt_ready);
	if (err) {
		printk("Bluetooth init failed (err %d)\n", err);
	}
	return 0;
}
