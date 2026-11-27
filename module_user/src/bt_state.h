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
 * @brief Bluetooth state, queried on demand.
 *
 * No cache and no locks: the kernel module owns the state, and only the shell main thread reads it
 * (that is also where every log line is written). A boot-time thread holding a mutex or writing to
 * the log file is what hung SceShell in 2.0.0/2.0.1, so there is nothing to share here.
 ******************************************************************************/

#ifndef BT_STATE_H
#define BT_STATE_H

#include <stdbool.h>

#include "ui_state.h"
#include "vqmbt.h"

/** Snapshot handed to the UI, with storage for the device name the snapshot points at. */
typedef struct BtRenderState {
    UiSnapshot ui;
    char name[VQMBT_SCE_DEVICE_NAME_MAX];
} BtRenderState;

/**
 * Flag that the bluetooth state may have changed. Callable from any thread.
 */
void bt_state_mark_dirty(void);

/**
 * Consume the dirty flag.
 *
 * @return True when the state changed since the last call.
 */
bool bt_state_take_dirty(void);

/**
 * Query the kernel module for a fresh snapshot and log it. Shell main thread only.
 *
 * @param out Receives the snapshot; out->ui.first_connected_name points into out->name.
 */
void bt_state_query(BtRenderState* out);

#endif  // BT_STATE_H
