/*
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef MT_TEST_MIC_APP_H_
#define MT_TEST_MIC_APP_H_

#include <stdbool.h>
#include <stdint.h>

/* Delete the bond, stop paging and wait for a new pairing. Asynchronous; the
 * answer repeats a request tag (see cmd.h).
 */
void app_forget(bool tagged, uint32_t tag);

/* Print the connection and tone state. Asynchronous; the answer repeats a
 * request tag (see cmd.h).
 */
void app_status(bool tagged, uint32_t tag);

#endif /* MT_TEST_MIC_APP_H_ */
