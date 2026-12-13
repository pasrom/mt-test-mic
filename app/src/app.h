/*
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef MT_TEST_MIC_APP_H_
#define MT_TEST_MIC_APP_H_

/* Delete the bond, stop paging and wait for a new pairing. Asynchronous. */
void app_forget(void);

/* Print the connection and tone state. Asynchronous. */
void app_status(void);

#endif /* MT_TEST_MIC_APP_H_ */
