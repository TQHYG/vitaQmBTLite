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

#include "bt_state.h"

#include <psp2/kernel/clib.h>
#include <stdatomic.h>

#include "log.h"

/**
 * Whether a device state means "connected".
 *
 * @param state Value returned by ksceBtGetConnectingInfo().
 * @return True for the two connected states.
 */
static bool is_linked(int state) {
    const int connected_hid = (state == (int)VQMBT_SCE_BT_STATE_CONNECTED_HID);
    const int connected = (state == (int)VQMBT_SCE_BT_STATE_CONNECTED);
    return (bool)(connected_hid | connected);
}

bool bt_state_query(BtRenderState* out) {
    if (out == NULL) {
        return false;
    }

    VqmbtDeviceInfo devices[VQMBT_MAX_DEVICES];
    sceClibMemset(out, 0, sizeof(*out));
    sceClibMemset(devices, 0, sizeof(devices));

    out->ui.bluetooth_on = kvqmbt_bluetooth_state();

    int count = kvqmbt_get_paired_devices(devices, VQMBT_MAX_DEVICES);
    if (count < 0) {
        LOG_ERROR("kvqmbt_get_paired_devices returned error 0x%08X", count);
        return false;
    }

    out->ui.paired_count = count;
    for (int idx = 0; idx < count; idx++) {
        if (!is_linked((int)devices[idx].state)) {
            continue;
        }
        if (out->ui.connected_count == 0) {
            sceClibSnprintf(out->name, sizeof(out->name), "%s", devices[idx].name);
            out->ui.first_connected_name = out->name;
        }
        out->ui.connected_count++;
    }

    VqmbtQueueStatus queue;
    sceClibMemset(&queue, 0, sizeof(queue));
    int ret = kvqmbt_queue_status(&queue);
    if (ret < 0) {
        LOG_ERROR("kvqmbt_queue_status returned error 0x%08X", ret);
        out->ui.queue_kind = UI_QUEUE_NONE;
    } else if (queue.state == VQMBT_QUEUE_RUNNING) {
        out->ui.queue_kind = queue.mode == VQMBT_QUEUE_MODE_DISCONNECT ? UI_QUEUE_DISCONNECT : UI_QUEUE_CONNECT;
    } else {
        out->ui.queue_kind = UI_QUEUE_NONE;
    }

    LOG_DEBUG(0, "Snapshot: bt_on=%d paired=%d connected=%d queue=%d name=\"%s\"", out->ui.bluetooth_on,
              out->ui.paired_count, out->ui.connected_count, out->ui.queue_kind, out->name);

    return true;
}
