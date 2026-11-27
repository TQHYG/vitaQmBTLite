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

#include "bt_state.h"

#include <psp2/kernel/clib.h>
#include <psp2/kernel/threadmgr.h>

#include "log.h"

static BtRenderState cached;
static SceUID lock_uid = -1;

/**
 * Lock the cached snapshot.
 */
static void lock(void) {
    if (lock_uid >= 0) {
        sceKernelLockMutex(lock_uid, 1, NULL);
    }
}

/**
 * Unlock the cached snapshot.
 */
static void unlock(void) {
    if (lock_uid >= 0) {
        sceKernelUnlockMutex(lock_uid, 1);
    }
}

int bt_state_start(void) {
    lock_uid = sceKernelCreateMutex("vqmbt-state-mutex", 0, 1, NULL);
    if (lock_uid < 0) {
        LOG_ERROR("sceKernelCreateMutex returned error 0x%08X", lock_uid);
        return (int)lock_uid;
    }

    sceClibMemset(&cached, 0, sizeof(cached));
    return 0;
}

void bt_state_stop(void) {
    if (lock_uid >= 0) {
        sceKernelDeleteMutex(lock_uid);
        lock_uid = -1;
    }
}

/**
 * Whether a device state means "connected".
 *
 * @param state Value returned by ksceBtGetConnectingInfo().
 * @return True for the two connected states.
 */
static bool is_connected(int state) {
    const int connected_hid = (state == (int)VQMBT_SCE_BT_STATE_CONNECTED_HID);
    const int connected = (state == (int)VQMBT_SCE_BT_STATE_CONNECTED);
    return (bool)(connected_hid | connected);
}

/**
 * Ask the kernel module for the current connection state of every paired device.
 *
 * @param out Receives the snapshot (written without touching the shared cache).
 */
static void collect(BtRenderState* out) {
    VqmbtDeviceInfo devices[VQMBT_MAX_DEVICES];
    sceClibMemset(devices, 0, sizeof(devices));

    out->ui.bluetooth_on = kvqmbt_bluetooth_state();

    int count = kvqmbt_get_paired_devices(devices, VQMBT_MAX_DEVICES);
    if (count < 0) {
        LOG_ERROR("kvqmbt_get_paired_devices returned error 0x%08X", count);
        count = 0;
    }

    out->ui.paired_count = count;
    out->ui.connected_count = 0;
    out->ui.first_connected_name = NULL;
    out->name[0] = '\0';

    for (int idx = 0; idx < count; idx++) {
        if (!is_connected((int)devices[idx].state)) {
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
        out->ui.queue_state = UI_QUEUE_DONE;
    } else {
        switch (queue.state) {
            case VQMBT_QUEUE_RUNNING:
                out->ui.queue_state = UI_QUEUE_RUNNING;
                break;
            case VQMBT_QUEUE_CANCELLED:
                out->ui.queue_state = UI_QUEUE_CANCELLED;
                break;
            case VQMBT_QUEUE_DONE:
                out->ui.queue_state = UI_QUEUE_DONE;
                break;
            case VQMBT_QUEUE_IDLE:
            default:
                out->ui.queue_state = UI_QUEUE_IDLE;
                break;
        }
        out->ui.queue_done = queue.done;
        out->ui.queue_total = queue.total;
    }

    LOG_DEBUG(0, "Snapshot: bt_on=%d paired=%d connected=%d queue=%d (%d/%d) name=\"%s\"", out->ui.bluetooth_on,
              out->ui.paired_count, out->ui.connected_count, out->ui.queue_state, out->ui.queue_done, out->ui.queue_total,
              out->name);
}

void bt_state_refresh(void) {
    BtRenderState fresh;
    sceClibMemset(&fresh, 0, sizeof(fresh));
    collect(&fresh);

    lock();
    cached = fresh;
    if (cached.ui.first_connected_name != NULL) {
        cached.ui.first_connected_name = cached.name;
    }
    unlock();
}

void bt_state_on_event(const VqmbtEvent* event) {
    if (event == NULL) {
        return;
    }

    switch (event->id) {
        case VQMBT_EVENT_QUEUE_PROGRESS:
        case VQMBT_EVENT_QUEUE_DONE: {
            // Cheap path: the queue already told us everything the row needs.
            lock();
            cached.ui.queue_state = event->id == VQMBT_EVENT_QUEUE_DONE ? UI_QUEUE_DONE : UI_QUEUE_RUNNING;
            if (event->id == VQMBT_EVENT_QUEUE_PROGRESS) {
                cached.ui.queue_done = (int)event->arg0;
                cached.ui.queue_total = (int)event->arg1;
            }
            unlock();
            break;
        }

        default:
            // Anything else can change which devices are connected: ask the kernel.
            bt_state_refresh();
            break;
    }
}

void bt_state_read(BtRenderState* out) {
    if (out == NULL) {
        return;
    }

    lock();
    *out = cached;
    unlock();

    if (out->ui.first_connected_name != NULL) {
        out->ui.first_connected_name = out->name;
    }
}
