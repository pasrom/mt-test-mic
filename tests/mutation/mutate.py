#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Mutation check for the unit tests: change one line of the code under test at a
time and see that the tests go red. Needs a Linux host that builds native_sim.

  mutate.py [--only SUBSTRING] [--build-dir DIR]

ZEPHYR_BASE must be set; libsbc must be a module of the workspace, or be given
with ZEPHYR_EXTRA_MODULES. The host needs gcc with 32-bit support and ASAN.
Every file is restored after each mutation. Exit 1 when a mutation survives
(the tests stay green) or does not apply.
"""

import argparse
import os
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
SRC = "app/src/"

# (test app, file, old text, new text). The old text must occur exactly once.
MUTATIONS = [
    # reconnect_policy.c
    (
        "unit",
        "reconnect_policy.c",
        "if (mode == p->page_mode) {\n\t\treturn;",
        "if (false) {\n\t\treturn;",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "(mode == RC_PAGE_SLOW) ? p->cfg->slow_retry_ms : p->cfg->retry_ms",
        "p->cfg->retry_ms",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "page_mode_set(p, RC_PAGE_FAST);\n}",
        "page_mode_set(p, RC_PAGE_SLOW);\n}",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "\tp->page_mode = RC_PAGE_NONE;\n\tp->backoff_ms = p->cfg->retry_ms;\n}\n\n/* The pause",
        "\tp->page_mode = RC_PAGE_NONE;\n}\n\n/* The pause",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "? p->cfg->slow_retry_max_ms",
        "? p->cfg->retry_max_ms",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "return p->auth_refused ? p->cfg->auth_refused_retry_ms : p->cfg->auth_retry_ms;",
        "return p->cfg->auth_retry_ms;",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "p->backoff_ms = MIN(delay_ms * 2U, max_ms);",
        "p->backoff_ms = MIN(delay_ms, max_ms);",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "if (p->page_mode == RC_PAGE_NONE) {\n\t\treturn RC_NONE;",
        "if (false) {\n\t\treturn RC_NONE;",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "MAX(p->cfg->peer_grace_ms, p->step_backoff_ms)",
        "p->step_backoff_ms",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "MIN(p->step_backoff_ms * 2U, p->cfg->retry_max_ms)",
        "p->step_backoff_ms",
    ),
    ("unit", "reconnect_policy.c", "\tp->step_backoff_ms = p->cfg->retry_ms;\n}", "}"),
    ("unit", "reconnect_policy.c", "\tp->link_closed_by_us = true;\n", ""),
    ("unit", "reconnect_policy.c", "|| reason == BT_HCI_ERR_LL_RESP_TIMEOUT", ""),
    (
        "unit",
        "reconnect_policy.c",
        "return p->auth_failures >= p->cfg->auth_failures;",
        "return p->auth_failures > p->cfg->auth_failures;",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "\t\tmode = RC_PAGE_AUTH;\n\t} else if (p->link_auth_failed)",
        "\t\tmode = RC_PAGE_SLOW;\n\t} else if (p->link_auth_failed)",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "\t\tmode = RC_PAGE_SLOW;\n\t} else if (rc_is_link_loss(reason))",
        "\t\tmode = RC_PAGE_FAST;\n\t} else if (rc_is_link_loss(reason))",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "(p->link_outgoing && !p->link_closed_by_us)",
        "p->link_outgoing",
    ),
    ("unit", "reconnect_policy.c", " || p->page_mode == RC_PAGE_NONE)", ")"),
    (
        "unit",
        "reconnect_policy.c",
        "\t\tmode = p->page_mode;",
        "\t\tmode = RC_PAGE_SLOW;",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "return MAX(p->cfg->peer_grace_ms, page_backoff(p));",
        "return page_backoff(p);",
    ),
    ("unit", "reconnect_policy.c", "\tp->auth_failures = 0U;\n", ""),
    (
        "unit",
        "reconnect_policy.c",
        "\tp->auth_refused = false;\n\tp->link_auth_failed = false;\n\tif",
        "\tp->link_auth_failed = false;\n\tif",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "\tp->link_auth_failed = false;\n\tif (p->page_mode == RC_PAGE_AUTH)",
        "\tif (p->page_mode == RC_PAGE_AUTH)",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "\t\tpage_mode_set(p, RC_PAGE_SLOW);\n\t}\n}\n\nint64_t",
        "\t}\n}\n\nint64_t",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "p->link_auth_failed = link_up;",
        "p->link_auth_failed = false;",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "\t\tp->auth_failures = p->cfg->auth_failures;\n",
        "",
    ),
    ("unit", "reconnect_policy.c", "\t\tp->auth_refused = true;\n", ""),
    ("unit", "reconnect_policy.c", "\t\tp->auth_failures++;\n", ""),
    ("unit", "reconnect_policy.c", "\t\tpage_mode_set(p, RC_PAGE_AUTH);\n", ""),
    (
        "unit",
        "reconnect_policy.c",
        "\t} else if (no_link) {\n\t\tpage_mode_set(p, RC_PAGE_SLOW);",
        "\t} else if (false) {\n\t\tpage_mode_set(p, RC_PAGE_SLOW);",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "return p->cfg->step_timeout_ms;",
        "return p->cfg->peer_grace_ms;",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "\t\treturn rc_page_retry(p);\n\t}\n\n\treturn RC_NONE;",
        "\t\treturn RC_NONE;\n\t}\n\n\treturn RC_NONE;",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "\trc_auth_ok(p);\n\trc_bonded(p);",
        "\trc_bonded(p);",
    ),
    (
        "unit",
        "reconnect_policy.c",
        "\trc_auth_ok(p);\n\trc_bonded(p);",
        "\trc_auth_ok(p);",
    ),
    ("unit", "reconnect_policy.c", "if (connected) {", "if (false) {"),
    ("unit", "reconnect_policy.c", "if (!central) {", "if (false) {"),
    ("unit", "reconnect_policy.c", "return seen & ~pending;", "return seen;"),
    (
        "unit",
        "reconnect_policy.h",
        "#define RC_REASON_MISSED BT_HCI_ERR_CONN_TIMEOUT",
        "#define RC_REASON_MISSED 0x13",
    ),
    ("unit", "reconnect_policy.c", "\tif (!link_present) {\n\t\treturn RC_UNBONDED_PAIR;", "\tif (false) {\n\t\treturn RC_UNBONDED_PAIR;"),
    ("unit", "reconnect_policy.c", "return same_conn ? RC_UNBONDED_TRACK_AND_CLOSE : RC_UNBONDED_IGNORE;", "return RC_UNBONDED_IGNORE;"),
    ("unit", "reconnect_policy.c", "return same_conn ? RC_UNBONDED_TRACK_AND_CLOSE : RC_UNBONDED_IGNORE;", "return RC_UNBONDED_TRACK_AND_CLOSE;"),
    # tone.c
    (
        "unit",
        "tone.c",
        "cfg->muted || now_ms < cfg->gap_until_ms",
        "now_ms < cfg->gap_until_ms",
    ),
    (
        "unit",
        "tone.c",
        "cfg->muted || now_ms < cfg->gap_until_ms",
        "cfg->muted || now_ms <= cfg->gap_until_ms",
    ),
    ("unit", "tone.c", "cfg->muted || now_ms < cfg->gap_until_ms", "cfg->muted"),
    ("unit", "tone.c", " || 2U * cfg->freq_hz >= rate;", ";"),
    ("unit", "tone.c", "2U * cfg->freq_hz >= rate", "2U * cfg->freq_hz > rate"),
    (
        "unit",
        "tone.c",
        "(float)cfg->amplitude * sinf(*phase)",
        "8000.0f * sinf(*phase)",
    ),
    (
        "unit",
        "tone.c",
        "TWO_PI * (float)cfg->freq_hz / (float)rate",
        "TWO_PI * 1000.0f / (float)rate",
    ),
    (
        "unit",
        "tone.c",
        "TWO_PI * (float)cfg->freq_hz / (float)rate",
        "TWO_PI * (float)cfg->freq_hz / 16000.0f",
    ),
    ("unit", "tone.c", "\t\t\t*phase -= TWO_PI;\n", ""),
    ("unit", "tone.c", "\t\t*phase += step;\n", ""),
    # cmd.c
    ("unit", "cmd.c", "return c == ' ' || c == '\\t'", "return c == ' '"),
    ("unit", "cmd.c", "if (*s < '0' || *s > '9') {", "if (*s < '0') {"),
    (
        "unit",
        "cmd.c",
        "if (n < MAX_ARGS && len < MAX_TOKEN - 1) {",
        "if (n < MAX_ARGS) {",
    ),
    (
        "unit",
        "cmd.c",
        "if (n < MAX_ARGS && len < MAX_TOKEN - 1) {",
        "if (len < MAX_TOKEN - 1) {",
    ),
    (
        "unit",
        "cmd.c",
        "tok[n][(len < MAX_TOKEN) ? len : 0] = '\\0';",
        "tok[n][MIN(len, MAX_TOKEN - 1)] = '\\0';",
    ),
    ("unit", "cmd.c", "if (v < min || v > max) {", "if (v > max) {"),
    ("unit", "cmd.c", "if (v < min || v > max) {", "if (v < min) {"),
    (
        "unit",
        "cmd.c",
        "if (*s == '\\0') {\n\t\treturn -EINVAL;",
        "if (false) {\n\t\treturn -EINVAL;",
    ),
    ("unit", "cmd.c", "if (argc - 1 > cmds[i].max_args) {", "if (false) {"),
    ("unit", "cmd.c", '{"tone", CMD_TONE, 2}', '{"tone", CMD_TONE, 1}'),
    ("unit", "cmd.c", '{"tone", CMD_TONE, 2}', '{"tone", CMD_TONE, MOST_ARGS}'),
    ("unit", "cmd.c", '{"gap", CMD_GAP, MOST_ARGS}', '{"gap", CMD_GAP, 1}'),
    ("unit", "cmd.c", "if (err == 0 && argc > 2) {", "if (err == 0 && argc > 3) {"),
    ("unit", "cmd.c", "if (strcmp(tok[2], \"at\") != 0) {", "if (false) {"),
    ("unit", "cmd.c", "parse_uint(tok[3], 0U, UINT32_MAX, &out->at)", "parse_uint(tok[3], 1U, UINT32_MAX, &out->at)"),
    ("unit", "cmd.c", "\t\t\t\tout->type = CMD_GAP_AT;\n", ""),
    (
        "unit",
        "cmd.c",
        "char tok[MAX_ARGS][MAX_TOKEN] = {0};",
        "char tok[MAX_ARGS][MAX_TOKEN];\n\ttok[0][0] = '\\0';",
    ),
    ("unit", "cmd.c", "if (err == 0 && argc == 3) {", "if (err == 0 && argc == 4) {"),
    (
        "unit",
        "cmd.c",
        "parse_uint(tok[2], 0U, CMD_AMP_MAX, &amp)",
        "parse_uint(tok[2], 0U, UINT32_MAX, &amp)",
    ),
    (
        "unit",
        "cmd.c",
        "parse_uint(tok[1], CMD_GAP_MS_MIN, CMD_GAP_MS_MAX, &out->ms)",
        "parse_uint(tok[1], 0U, CMD_GAP_MS_MAX, &out->ms)",
    ),
    ("unit", "cmd.c", ".amp = CMD_AMP_KEEP, .tagged", ".amp = 0, .tagged"),
    (
        "unit",
        "cmd.c",
        "if (strcmp(tok[0], cmds[i].name) != 0) {",
        "if (strncmp(tok[0], cmds[i].name, 4) != 0) {",
    ),
    ("unit", "cmd.c", "if (n != CMD_TAG_DIGITS) {", "if (n > CMD_TAG_DIGITS) {"),
    ("unit", "cmd.c", "if (n != CMD_TAG_DIGITS) {", "if (n < CMD_TAG_DIGITS) {"),
    ("unit", "cmd.c", "v = (v << 4) | d;", "v = (v << 3) | d;"),
    ("unit", "cmd.c", "d = (uint32_t)(*s - 'A') + 10U;", "d = (uint32_t)(*s - 'A');"),
    ("unit", "cmd.c", "} else if (*s >= 'A' && *s <= 'F') {", "} else if (*s >= 'A' && *s <= 'G') {"),
    ("unit", "cmd.c", "\t\targc--;\n", ""),
    ("unit", "cmd.c", "err = parse_tag(&tok[argc - 1][1], &tag);", "err = parse_tag(&tok[argc - 1][0], &tag);"),
    ("unit", "cmd.c", ".tagged = tagged, .tag = tag};", ".tagged = tagged, .tag = 0U};"),
    # msbc.c
    ("unit", "msbc.c", "{0x08U, 0x38U, 0xC8U, 0xF8U}", "{0x08U, 0x38U, 0xC8U, 0x08U}"),
    (
        "unit",
        "msbc.c",
        "msbc_seq = (msbc_seq + 1U) & 0x03U;",
        "msbc_seq = (msbc_seq + 1U) & 0x01U;",
    ),
    ("unit", "msbc.c", "\tmsbc_seq = 0;\n", ""),
    ("unit", "msbc.c", "pkt[0] = MSBC_H2_SYNC;", "pkt[0] = 0x00;"),
    ("unit", "msbc.c", "\tmemset(pkt_out, 0, MSBC_SCO_PKT_LEN);\n", ""),
    (
        "unit",
        "msbc.c",
        "enc_params.s16SamplingFreq = SBC_sf16000;",
        "enc_params.s16SamplingFreq = SBC_sf32000;",
    ),
    (
        "unit",
        "msbc.c",
        "if (net_buf_tailroom(buf) < MSBC_SCO_PKT_LEN) {\n\t\treturn -ENOMEM;\n\t}\n\n\terr",
        "if (false) {\n\t\treturn -ENOMEM;\n\t}\n\n\terr",
    ),
    (
        "unit",
        "msbc.c",
        "if (net_buf_tailroom(buf) < MSBC_SCO_PKT_LEN) {\n\t\treturn -ENOMEM;\n\t}\n\n\tpkt",
        "if (false) {\n\t\treturn -ENOMEM;\n\t}\n\n\tpkt",
    ),
    ("unit", "msbc.c", "\t(void)net_buf_add(buf, MSBC_SCO_PKT_LEN);\n", ""),
    ("msbc_error", "msbc.c", "if (encoded != MSBC_SBC_FRAME_LEN) {", "if (false) {"),
    (
        "msbc_error",
        "msbc.c",
        "\tif (err < 0) {\n\t\treturn err;\n\t}\n\n\t(void)net_buf_add",
        "\t(void)net_buf_add",
    ),
    # msbc.c, link parts
    (
        "unit",
        "msbc.c",
        "if (pcm_samples == 0U || MSBC_PCM_SAMPLES % pcm_samples != 0U) {",
        "if (pcm_samples == 0U) {",
    ),
    (
        "unit",
        "msbc.c",
        "if (pcm_samples == 0U || MSBC_PCM_SAMPLES % pcm_samples != 0U) {",
        "if (MSBC_PCM_SAMPLES % (pcm_samples | 1U) != 0U) {",
    ),
    (
        "unit",
        "msbc.c",
        "if (MSBC_SCO_PKT_LEN % parts != 0U || mtu < MSBC_SCO_PKT_LEN / parts) {",
        "if (mtu < MSBC_SCO_PKT_LEN / parts) {",
    ),
    (
        "unit",
        "msbc.c",
        "if (MSBC_SCO_PKT_LEN % parts != 0U || mtu < MSBC_SCO_PKT_LEN / parts) {",
        "if (MSBC_SCO_PKT_LEN % parts != 0U || mtu <= MSBC_SCO_PKT_LEN / parts) {",
    ),
    (
        "unit",
        "msbc.c",
        "if (MSBC_SCO_PKT_LEN % parts != 0U || mtu < MSBC_SCO_PKT_LEN / parts) {",
        "if (MSBC_SCO_PKT_LEN % parts != 0U || mtu < MSBC_SCO_PKT_LEN) {",
    ),
    ("unit", "msbc.c", "\treturn (int)parts;\n", "\treturn 1;\n"),
    # msbc.c, split
    ("unit", "msbc.c", "split_len = MSBC_SCO_PKT_LEN / parts;", "split_len = MSBC_SCO_PKT_LEN / 2U;"),
    ("unit", "msbc.c", "\tsplit_rest_len = 0U;\n\tsplit_off = 0U;\n}", "\tsplit_off = 0U;\n}"),
    ("unit", "msbc.c", "return split_off < split_rest_len;", "return split_off <= split_rest_len;"),
    ("unit", "msbc.c", "\tsplit_off = 0U;\n\tif (split_rest_len > 0U) {", "\tif (split_rest_len > 0U) {"),
    (
        "unit",
        "msbc.c",
        "memcpy(split_rest, net_buf_remove_mem(buf, split_rest_len), split_rest_len);",
        "(void)net_buf_remove_mem(buf, split_rest_len);",
    ),
    ("unit", "msbc.c", "net_buf_add_mem(buf, &split_rest[split_off], split_len);", "net_buf_add_mem(buf, split_rest, split_len);"),
    ("unit", "msbc.c", "\tsplit_off += split_len;\n", ""),
    # msbc.c, prepared frames
    ("unit", "msbc.c", "pkt[MSBC_SCO_PKT_LEN - MSBC_PAD_LEN] = 0U;", ""),
    (
        "unit",
        "msbc.c",
        "memcpy(&pkt[MSBC_H2_HDR_LEN], frame, MSBC_SBC_FRAME_LEN);",
        "memcpy(&pkt[MSBC_H2_HDR_LEN], frame, MSBC_SBC_FRAME_LEN - 1U);",
    ),
    ("unit", "msbc.c", "\tpkt = net_buf_add(buf, MSBC_SCO_PKT_LEN);\n\tmsbc_h2(pkt);", "\tpkt = net_buf_add(buf, MSBC_SCO_PKT_LEN);\n\tpkt[0] = 1U;"),
    # frame_ring.c
    ("unit", "frame_ring.c", "if (r->count == r->cap) {", "if (r->count > r->cap) {"),
    ("unit", "frame_ring.c", "if (r->count == 0U) {", "if (r->count > r->cap) {"),
    ("unit", "frame_ring.c", "tail = (r->head + r->count) % r->cap;", "tail = r->count % r->cap;"),
    ("unit", "frame_ring.c", "r->head = (r->head + 1U) % r->cap;", "r->head = r->head + 1U;"),
    ("unit", "frame_ring.c", "\tr->head = 0U;\n\tr->count = 0U;", "\tr->head = 0U;"),
    ("unit", "frame_ring.c", "return r->cap - r->count;", "return r->cap;"),
    # clip_fmt.c
    ("unit", "clip_fmt.c", 'if (memcmp(hdr, "MTCL", 4) != 0) {', 'if (memcmp(hdr, "MTCL", 3) != 0) {'),
    ("unit", "clip_fmt.c", "if (hdr[4] != CLIP_VERSION || hdr[5] != CLIP_FRAME_LEN) {", "if (hdr[4] != CLIP_VERSION) {"),
    ("unit", "clip_fmt.c", "if (hdr[4] != CLIP_VERSION || hdr[5] != CLIP_FRAME_LEN) {", "if (hdr[5] != CLIP_FRAME_LEN) {"),
    (
        "unit",
        "clip_fmt.c",
        "(uint64_t)frames * CLIP_FRAME_LEN > (uint64_t)(area_size - CLIP_HDR_LEN)",
        "frames * CLIP_FRAME_LEN > area_size - CLIP_HDR_LEN",
    ),
    (
        "unit",
        "clip_fmt.c",
        "(uint64_t)frames * CLIP_FRAME_LEN > (uint64_t)(area_size - CLIP_HDR_LEN)",
        "(uint64_t)frames * CLIP_FRAME_LEN > (uint64_t)area_size",
    ),
    ("unit", "clip_fmt.c", "if (area_size < CLIP_HDR_LEN ||", "if (false ||"),
    ("unit", "clip_fmt.c", "out->crc32 = sys_get_le32(&hdr[12]);", "out->crc32 = sys_get_le32(&hdr[8]);"),
    ("unit", "clip_fmt.c", "memcpy(out->sha256, &hdr[16], CLIP_SHA256_LEN);", "memcpy(out->sha256, &hdr[16], CLIP_SHA256_LEN - 1U);"),
    # cmd.c, play
    ('unit', 'cmd.c', 'if (strcmp(tok[1], "clip") == 0) {', 'if (strcmp(tok[1], "stop") != 0) {'),
    ('unit', 'cmd.c', '{"play", CMD_PLAY, 1}', '{"play", CMD_PLAY, 2}'),
    # sco_codec.c
    ("unit", "sco_codec.c", "if (air_mode == SCO_AIR_CVSD) {", "if (air_mode == SCO_AIR_CVSD && codec_id != SCO_CODEC_MSBC) {"),
    ("unit", "sco_codec.c", "if (air_mode != SCO_AIR_TRANSPARENT) {", "if (false) {"),
    ("unit", "sco_codec.c", "if (codec_id == SCO_CODEC_MSBC) {", "if (codec_id != SCO_CODEC_LC3_SWB) {"),
    ("unit", "sco_codec.c", "if (codec_id == SCO_CODEC_LC3_SWB) {", "if (true) {"),
    ("unit", "sco_codec.c", 'return strcmp(codec, "down") == 0 || strcmp(codec, "msbc") == 0;', 'return strcmp(codec, "msbc") == 0;'),
    ("unit", "sco_codec.c", 'return strcmp(codec, "down") == 0 || strcmp(codec, "msbc") == 0;', 'return strcmp(codec, "down") == 0;'),
    ("unit", "sco_codec.c", 'return strcmp(codec, "down") == 0 || strcmp(codec, "msbc") == 0;', 'return strcmp(codec, "cvsd") != 0;'),
    ("unit", "sco_codec.c", 'if (err != 0 && (strcmp(codec, "msbc") == 0 || strcmp(codec, "cvsd") == 0)) {', 'if (err != 0) {'),
    ("unit", "sco_codec.c", 'if (err != 0 && (strcmp(codec, "msbc") == 0 || strcmp(codec, "cvsd") == 0)) {', 'if (strcmp(codec, "msbc") == 0 || strcmp(codec, "cvsd") == 0) {'),
    ("unit", "sco_codec.c", 'if (err != 0 && (strcmp(codec, "msbc") == 0 || strcmp(codec, "cvsd") == 0)) {', 'if (err != 0 && strcmp(codec, "msbc") == 0) {'),
    # sco_fail.c
    ("unit", "sco_fail.c", "\tf->seen++;\n", ""),
    ("unit", "sco_fail.c", '(f->seen == 0U) ? "never" : "none"', '(f->seen != 0U) ? "never" : "none"'),
    ("unit", "sco_fail.c", "if (f->step == NULL) {", "if (f->step != NULL) {"),
    ("unit", "sco_fail.c", "if (f->detail == NULL) {", "if (true) {"),
    ("unit", "sco_fail.c", "\tf->detail = detail;\n", ""),
    ("unit", "sco_fail.c", "\tf->at = f->seen;\n", ""),
    ("unit", "sco_fail.c", "\tf->link = (struct sco_link){0};\n", ""),
    ("unit", "sco_fail.c", "\t\t.known = true,\n", ""),
    ("unit", "sco_fail.c", "\t\t.esco = esco,\n", ""),
    ("unit", "sco_fail.c", "\tf->fail_link = f->link;\n", ""),
    ("unit", "sco_fail.c", "if (!l->known) {", "if (false) {"),
    ("unit", "sco_fail.c", 'l->esco ? "esco" : "sco"', 'l->esco ? "sco" : "esco"'),
    ("unit", "sco_fail.c", "(l->esco ? l->interval : 6U) * 625U", "(l->esco ? l->interval : 6U) * 600U"),
    ("unit", "sco_fail.c", "(l->esco ? l->interval : 6U) * 625U", "l->interval * 625U"),
    ("unit", "tone.c", "return cfg->muted || now_ms < cfg->gap_until_ms;", "return cfg->muted;"),
    ("unit", "tone.c", "return cfg->muted || now_ms < cfg->gap_until_ms;", "return cfg->muted || now_ms <= cfg->gap_until_ms;"),
    # uplink_play.c
    ("unit", "uplink_play.c", "if (r.gen != p->generation) {\n\t\treturn false;\n\t}\n\tfor", "if (r.gen == p->generation) {\n\t\treturn false;\n\t}\n\tfor"),
    ("unit", "uplink_play.c", "if (r.gen != p->generation) {\n\t\treturn false;\n\t}\n\t/* Frames", "if (false) {\n\t\treturn false;\n\t}\n\t/* Frames"),
    ("unit", "uplink_play.c", "\tp->state = UPLINK_PLAY_ERROR;\n\treturn true;", "\tp->state = UPLINK_PLAY_ERROR;\n\treturn false;"),
    ("unit", "clip_fmt.c", "return CLIP_HDR_LEN + pos * CLIP_FRAME_LEN;", "return pos * CLIP_FRAME_LEN;"),
    ("unit", "clip_fmt.c", "return CLIP_HDR_LEN + pos * CLIP_FRAME_LEN;", "return CLIP_HDR_LEN + pos;"),
    ("unit", "uplink_play.c", "if (p->read_pos >= p->frames) {", "if (p->read_pos > p->frames) {"),
    ("unit", "uplink_play.c", "\t\t\tp->underruns++;\n", ""),
    ("unit", "uplink_play.c", "\t\t\tp->underruns++;\n\t\t\t*refill = true;", "\t\t\tp->underruns++;"),
    ("unit", "uplink_play.c", "\t\tp->sent++;\n", ""),
    ("unit", "uplink_play.c", "if (gen == p->generation) {\n\t\tp->sent++;", "if (true) {\n\t\tp->sent++;"),
    ("unit", "uplink_play.c", "if (hold || p->state == UPLINK_PLAY_ERROR) {", "if (p->state == UPLINK_PLAY_ERROR) {"),
    ("unit", "uplink_play.c", "if (hold || p->state == UPLINK_PLAY_ERROR) {", "if (hold) {"),
    ("unit", "uplink_play.c", "\tframe_ring_reset(p->ring);\n\tp->state = UPLINK_PLAY_ERROR;", "\tp->state = UPLINK_PLAY_ERROR;"),
    ("unit", "uplink_play.c", "*refill = frame_ring_count(p->ring) < p->ring->cap / 2U;", "*refill = frame_ring_count(p->ring) <= p->ring->cap / 2U;"),
    ("unit", "uplink_play.c", "*refill = frame_ring_count(p->ring) < p->ring->cap / 2U;", "*refill = false;"),
    ("unit", "uplink_play.c", "p->read_pos = r.pos + r.n;", "p->read_pos = r.n;"),
    ("unit", "uplink_play.c", "r.n = MIN_U32(r.n, p->frames - p->read_pos);", ""),
    ("unit", "uplink_play.c", "r.n = MIN_U32(frame_ring_space(p->ring), max);", "r.n = max;"),
    ("unit", "uplink_play.c", "if (p->state == UPLINK_PLAY_CLIP) {\n\t\tr.n", "if (p->state != UPLINK_PLAY_TONE) {\n\t\tr.n"),
    ("unit", "uplink_play.c", "\tframe_ring_reset(p->ring);\n\tp->generation++;\n\tp->frames", "\tp->generation++;\n\tp->frames"),
    ("unit", "uplink_play.c", "\tp->generation++;\n\tp->frames", "\tp->frames"),
    ("unit", "uplink_play.c", "\tp->generation++;\n\tp->state = UPLINK_PLAY_TONE;", "\tp->state = UPLINK_PLAY_TONE;"),
    ("unit", "uplink_play.c", "\tframe_ring_reset(p->ring);\n\tp->generation++;\n\tp->state", "\tp->generation++;\n\tp->state"),
    ("unit", "uplink_play.c", "\tp->underruns = 0U;\n", ""),
    ("unit", "uplink_play.c", "\tp->sent = 0U;\n", ""),
    ("unit", "uplink_play.c", "\tp->read_pos = 0U;\n", ""),
    ("unit", "uplink_play.c", "if (p->state == UPLINK_PLAY_TONE) {\n\t\treturn UPLINK_SRC_TONE;", "if (false) {\n\t\treturn UPLINK_SRC_TONE;"),
    ("unit", "uplink_play.c", "return (state < sizeof(name) / sizeof(name[0])) ? name[state] : \"?\";", "return name[state & 3U];"),
    # The scheduled gap.
    ("unit", "uplink_play.h", "DIV_ROUND_UP((ms) * 2U, 15U)", "((ms) * 2U / 15U)"),
    ("unit", "uplink_play.h", "DIV_ROUND_UP((ms) * 2U, 15U)", "DIV_ROUND_UP((ms) * 2U, 16U)"),
    ("unit", "uplink_play.c", "\tp->played = 0U;\n", ""),
    ("unit", "uplink_play.c", "\tp->gap = UPLINK_GAP_NONE;\n\tp->state = UPLINK_PLAY_CLIP;", "\tp->state = UPLINK_PLAY_CLIP;"),
    ("unit", "uplink_play.c", "if (p->gap != UPLINK_GAP_DONE) {", "if (false) {"),
    ("unit", "uplink_play.c", "if (p->gap != UPLINK_GAP_DONE) {", "if (true) {"),
    ("unit", "uplink_play.c", "if (p->gap == UPLINK_GAP_ARMED && p->played == p->gap_at) {", "if (p->gap == UPLINK_GAP_ARMED) {"),
    ("unit", "uplink_play.c", "if (--p->gap_left == 0U) {", "if (--p->gap_left <= 1U) {"),
    ("unit", "uplink_play.c", "\t\tp->played++;\n", ""),
    ("unit", "uplink_play.c", "if (ms == 0U) {", "if (false) {"),
    ("unit", "uplink_play.c", "if (p->state != UPLINK_PLAY_CLIP) {\n\t\treturn -EPERM;", "if (p->state == UPLINK_PLAY_TONE) {\n\t\treturn -EPERM;"),
    ("unit", "uplink_play.c", "if (p->gap == UPLINK_GAP_ARMED || p->gap == UPLINK_GAP_HELD) {", "if (p->gap == UPLINK_GAP_ARMED) {"),
    ("unit", "uplink_play.c", "if (p->gap == UPLINK_GAP_ARMED || p->gap == UPLINK_GAP_HELD) {", "if (p->gap == UPLINK_GAP_HELD) {"),
    ("unit", "uplink_play.c", "if (at < p->played) {", "if (at <= p->played) {"),
    ("unit", "uplink_play.c", "if (at >= p->frames) {", "if (at > p->frames) {"),
    ("unit", "uplink_play.c", "\tp->gap_at = at;\n", ""),
    ("unit", "uplink_play.c", "if (p->gap == UPLINK_GAP_NONE) {\n\t\treturn snprintf(buf, size, \"none\");", "if (false) {\n\t\treturn snprintf(buf, size, \"none\");"),
    ("unit", "uplink_play.c", "{\"none\", \"armed\", \"held\", \"done\"}", "{\"none\", \"armed\", \"done\", \"held\"}"),
    ("unit", "uplink_play.c", "(p->gap < ARRAY_SIZE(name)) ? name[p->gap] : \"?\"", "name[p->gap & 3U]"),
]


def run(cmd, **kw):
    return subprocess.run(
        cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, **kw
    )


# Each test app is built twice: as in CI, and with AddressSanitizer, so that a
# mutated bounds check shows as well. ASAN changes the stack layout, which can
# hide a read of stale stack that the plain build shows, so both count.
VARIANTS = {
    "plain": ["-DBOARD=native_sim"],
    "asan": ["-DBOARD=native_sim/native/64", "-DCONFIG_ASAN=y"],
}


def configure(app, build, variant):
    args = ["cmake", "-GNinja", "-B", str(build), "-S", str(ROOT / "tests" / app)]
    args += VARIANTS[variant]
    if os.environ.get("ZEPHYR_EXTRA_MODULES"):
        args.append("-DZEPHYR_EXTRA_MODULES=" + os.environ["ZEPHYR_EXTRA_MODULES"])
    r = run(args)
    if r.returncode != 0:
        sys.exit(f"configuring {app} ({variant}) failed:\n{r.stdout[-3000:]}")


def test_one(build):
    """'pass', 'fail', or 'build' for a build failure."""
    if run(["ninja", "-C", str(build)]).returncode != 0:
        return "build"
    try:
        r = run([str(build / "zephyr" / "zephyr.exe")], timeout=120)
    except subprocess.TimeoutExpired:
        return "fail"
    ok = r.returncode == 0 and "PROJECT EXECUTION SUCCESSFUL" in r.stdout
    return "pass" if ok else "fail"


def test(builds):
    """The first variant that does not pass decides; the later ones are not run."""
    for build in builds:
        result = test_one(build)
        if result != "pass":
            return result
    return "pass"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--only")
    ap.add_argument("--build-dir", default="/tmp/mt-test-mic-mutation")
    a = ap.parse_args()

    builds = {}
    for app in sorted({m[0] for m in MUTATIONS}):
        builds[app] = []
        for variant in VARIANTS:
            build = pathlib.Path(a.build_dir) / app / variant
            configure(app, build, variant)
            builds[app].append(build)
        if test(builds[app]) != "pass":
            sys.exit(f"{app}: the tests fail without any mutation")

    bad = 0
    for i, (app, name, old, new) in enumerate(MUTATIONS, 1):
        if a.only and a.only not in name + old:
            continue
        path = ROOT / SRC / name
        text = path.read_text()
        if text.count(old) != 1:
            print(f"{i:3} NOT APPLIED  {name}: {old!r}")
            bad += 1
            continue
        try:
            path.write_text(text.replace(old, new))
            result = test(builds[app])
        finally:
            path.write_text(text)
        verdict = {"fail": "killed", "build": "BUILD ERROR", "pass": "SURVIVED"}[result]
        if result != "fail":
            bad += 1
        first = old.strip().splitlines()[0]
        print(f"{i:3} {verdict:12} {name}: {first}")

    # Leave the build dirs with the code as it is.
    for app_builds in builds.values():
        for build in app_builds:
            run(["ninja", "-C", str(build)])
    print(f"{len(MUTATIONS)} mutations, {bad} not killed")
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
