/*
 * SPDX-License-Identifier: Apache-2.0
 */

/* Serial console commands, one per line. See cmd.h for the syntax. Every
 * line is answered with "cmd: ok <line>" or "cmd: error <errno> <line>".
 */

#include <zephyr/console/console.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include "app.h"
#include "cmd.h"
#include "codec_tone.h"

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
		}
	}
}

K_THREAD_DEFINE(console_tid, CONFIG_APP_CONSOLE_THREAD_STACK_SIZE, console_thread, NULL, NULL,
		NULL, CONFIG_APP_CONSOLE_THREAD_PRIO, 0, 0);
