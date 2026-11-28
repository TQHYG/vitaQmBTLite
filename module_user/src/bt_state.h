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
 * @brief Bluetooth state queries and non-blocking background worker.
 *
 * SceBt kernel queries (ksceBtGetRegisteredInfo / ksceBtGetConnectingInfo) can stall while the
 * bluetooth stack toggles or negotiates a link. Running them on a lazily-started worker thread
 * (never created during SceShell boot, sleeping when the Quick Menu is closed, making zero PAF or
 * file-I/O calls) keeps the Quick Menu UI smooth at 60 fps and button clicks instantaneous.
 ******************************************************************************/

#ifndef BT_STATE_H
#define BT_STATE_H

#include <stdbool.h>
#include <stdint.h>

#include "ui_state.h"
#include "vqmbt.h"

/** Snapshot handed to the UI, with storage for the device name the snapshot points at. */
typedef struct BtRenderState {
    UiSnapshot ui;
    char name[VQMBT_SCE_DEVICE_NAME_MAX];
} BtRenderState;

/**
 * Query the kernel module for a fresh snapshot synchronously.
 *
 * @param out Receives the snapshot; out->ui.first_connected_name points into out->name.
 * @return True when the kernel module answered, false when it is missing or bluetooth is unusable.
 */
bool bt_state_query(BtRenderState* out);

/**
 * Start the background query/action worker thread if it is not already running.
 *
 * Called lazily when the Quick Menu opens (never during SceShell boot).
 *
 * @return True when the worker is running.
 */
bool bt_state_worker_start(void);

/**
 * Stop the background worker thread and release its kernel objects. Safe to call if never started.
 */
void bt_state_worker_stop(void);

/**
 * Wake the background worker to collect a fresh bluetooth snapshot. Non-blocking.
 */
void bt_state_request_refresh(void);

/**
 * Queue a connect-all or disconnect-all request on the background worker. Non-blocking.
 *
 * @param mode Queue mode to pass to kvqmbt_queue_start().
 * @return Monotonic action generation; pass to bt_state_try_get() so stale in-flight polls cannot
 *         overwrite an optimistic UI state before this action has run.
 */
uint32_t bt_state_request_action(VqmbtQueueMode mode);

/**
 * Try to read the latest published snapshot without blocking.
 *
 * @param out Receives the snapshot with out->ui.first_connected_name relocated to out->name.
 * @param seq_out Receives the snapshot sequence number (changes on every new publication).
 * @param min_action_gen Minimum completed action generation required; older snapshots are ignored.
 * @return True when a fresh, consistent snapshot was copied into `out`.
 */
bool bt_state_try_get(BtRenderState* out, uint32_t* seq_out, uint32_t min_action_gen);

#endif  // BT_STATE_H
