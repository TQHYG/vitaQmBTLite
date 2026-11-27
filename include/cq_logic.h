/*
This file is part of vitaQmBTLite.
Copyright © 2026 TQHYG

This program is free software: you can redistribute it and/or modify it under
the terms of the GNU General Public License as published by the Free Software
Foundation, version 3 of the License.

This program is distributed in the hope that it will be useful, but WITHOUT
ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License along with
this program. If not, see <https://www.gnu.org/licenses/>.
*/

/******************************************************************************
 * @file
 * @brief Device selection decisions for the "connect every paired device" queue.
 *
 * Deliberately free of any SCE dependency so that it can be unit tested on the host.
 ******************************************************************************/

#ifndef CQ_LOGIC_H
#define CQ_LOGIC_H

#include <stdbool.h>

/** What to do with one paired device when planning a run. */
typedef enum CqVerdict : int {
    CQ_VERDICT_TRY = 0,      // Disconnected: attempt to connect.
    CQ_VERDICT_SKIP_LINKED,  // Already connected or in the middle of a transition.
} CqVerdict;

/** How to react to the return value of ksceBtStartConnect(). */
typedef enum CqStartResult : int {
    CQ_START_QUEUED = 0,            // Started; wait for the asynchronous result.
    CQ_START_SKIP_NOT_CONNECTABLE,  // Device only accepts device-initiated connections.
    CQ_START_RETRY_BUSY,            // Protocol stack is busy; back off and retry.
    CQ_START_FAILED,                // Give up on this device.
} CqStartResult;

/** Maximum number of back-offs after a busy protocol stack before skipping the device. */
#define CQ_BUSY_RETRIES 4

/** Back-off applied between busy retries, in microseconds. */
#define CQ_BUSY_BACKOFF_US 25000

/**
 * Decide whether a paired device participates in a run.
 *
 * @param state Value returned by ksceBtGetConnectingInfo().
 * @return CQ_VERDICT_TRY for disconnected devices, CQ_VERDICT_SKIP_LINKED otherwise.
 */
CqVerdict cq_verdict(int state);

/**
 * Classify the return value of ksceBtStartConnect().
 *
 * @param ret Return value (0 or positive on success, negative SCE error otherwise).
 * @return What the queue should do next.
 */
CqStartResult cq_classify_start(int ret);

/**
 * Whether another busy retry is allowed.
 *
 * @param retries Number of retries already performed for the current device.
 * @return True when one more retry may be attempted.
 */
bool cq_can_retry_busy(int retries);

#endif  // CQ_LOGIC_H
