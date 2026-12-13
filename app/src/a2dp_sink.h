/*
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef A2DP_SINK_H_
#define A2DP_SINK_H_

#include <stddef.h>

/* Register the A2DP sink SDP record, SBC endpoint and callbacks. */
int a2dp_sink_init(void);

/* The stream state and the media received so far, as fields for the
 * console's status line, starting with a space.
 */
void a2dp_sink_status(char *buf, size_t size);

#endif /* A2DP_SINK_H_ */
