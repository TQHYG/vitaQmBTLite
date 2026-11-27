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
 * @brief Bluetooth state shared between the kernel event thread and the UI.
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

int bt_state_start(void);
void bt_state_stop(void);

/**
 * Query the kernel module and cache a fresh snapshot. Callable from any thread.
 */
void bt_state_refresh(void);

/**
 * Fold one kernel event into the cached snapshot. Callable from any thread.
 *
 * @param event Event delivered by the kernel module.
 */
void bt_state_on_event(const VqmbtEvent* event);

/**
 * Copy the cached snapshot for rendering.
 *
 * @param out Receives the snapshot; out->ui.first_connected_name points into out->name.
 */
void bt_state_read(BtRenderState* out);

#endif  // BT_STATE_H
