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
 * @brief Bluetooth state, queried on demand from the shell main thread.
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
 * Query the kernel module for a fresh snapshot and log it. Shell main thread only.
 *
 * @param out Receives the snapshot; out->ui.first_connected_name points into out->name.
 * @return True when the kernel module answered, false when it is missing or bluetooth is unusable.
 */
bool bt_state_query(BtRenderState* out);

#endif  // BT_STATE_H
