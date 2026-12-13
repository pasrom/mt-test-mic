/*
 * SPDX-License-Identifier: Apache-2.0
 */

/* Serial console commands, one per line. See cmd.h for the syntax. Every
 * line is answered with "cmd: ok <line>" or "cmd: error <errno> <line>".
 */

#include <errno.h>
#include <string.h>

#include <zephyr/console/console.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include "app.h"
#include "cmd.h"
#include "codec_tone.h"
#include "sco_codec.h"
#if defined(CONFIG_APP_CLIP)
#include "uplink.h"
#endif

/* "play clip" and "play stop". Returns 0, or an error with *why set. */
static int play(const struct cmd *cmd, const char **why)
{
#if defined(CONFIG_APP_CLIP)
	const char *codec = app_sco_codec();

	if (cmd->play == CMD_PLAY_STOP) {
		uplink_stop();
		return 0;
	}
	if (strcmp(codec, "error") == 0) {
		*why = "the audio link failed to start";
		return -EIO;
	}
	if (!sco_codec_allows_clip(codec)) {
		*why = "the audio link does not run mSBC, which the clip needs";
		return -ENOTSUP;
	}
	if (uplink_play_clip() != 0) {
		*why = "no valid clip, see scripts/clip.sh";
		return -ENOENT;
	}
	return 0;
#else
	ARG_UNUSED(cmd);
#if defined(CONFIG_APP_HFP_HF_MSBC_OVER_HCI) && DT_NODE_EXISTS(DT_NODELABEL(clip_partition))
	*why = "the clip is turned off in this build (CONFIG_APP_CLIP=n)";
#elif defined(CONFIG_APP_HFP_HF_MSBC_OVER_HCI)
	*why = "this board has no clip partition";
#else
	*why = "needs a build with mSBC";
#endif
	return -ENOTSUP;
#endif
}

static void console_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	console_getline_init();

	while (true) {
		char *line = console_getline();
		struct cmd cmd;
		int err;

		err = cmd_parse(line, &cmd);
		if (err != 0) {
			printk("cmd: error %d %s\n", err, line);
			continue;
		}

		if (cmd.type == CMD_PLAY) {
			/* Runs first, so that a refusal is answered as an error. */
			const char *why = NULL;

			err = play(&cmd, &why);
			if (err != 0) {
				char req[16] = "";

				/* The reason carries the tag, as the answers of
				 * status and forget do.
				 */
				if (cmd.tagged) {
					(void)snprintk(req, sizeof(req), "req=#%08x ", cmd.tag);
				}
				printk("cmd: error %d %s\nplay: %s%s\n", err, line, req, why);
			} else {
				printk("cmd: ok %s\n", line);
			}
			continue;
		}

		/* Before the command runs: forget and status answer from the
		 * reconnect thread, which may print first otherwise.
		 */
		printk("cmd: ok %s\n", line);

		switch (cmd.type) {
		case CMD_MUTE:
			codec_tone_mute(true);
			break;
		case CMD_UNMUTE:
			codec_tone_mute(false);
			break;
		case CMD_TONE:
			codec_tone_set(cmd.hz, cmd.amp);
			break;
		case CMD_GAP:
			codec_tone_gap(cmd.ms);
			break;
		case CMD_FORGET:
			app_forget(cmd.tagged, cmd.tag);
			break;
		case CMD_STATUS:
			app_status(cmd.tagged, cmd.tag);
			break;
		case CMD_PLAY:
			/* Answered above. */
			break;
		}
	}
}

K_THREAD_DEFINE(console_tid, CONFIG_APP_CONSOLE_THREAD_STACK_SIZE, console_thread, NULL, NULL,
		NULL, CONFIG_APP_CONSOLE_THREAD_PRIO, 0, 0);
