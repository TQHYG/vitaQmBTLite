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
 ******************************************************************************/

#include "bt_state.h"

#include <psp2/kernel/clib.h>
#include <psp2/kernel/threadmgr.h>
#include <stdatomic.h>

/** Worker thread configuration (low priority, small stack, no PAF calls). */
#define WORKER_PRIORITY 0x10000100
#define WORKER_STACK_SIZE 0x2000
#define WORKER_JOIN_TIMEOUT_US (500U * 1000U)

/** Event flag bits waking the worker thread. */
#define FLAG_REFRESH 0x1U
#define FLAG_ACTION 0x2U
#define FLAG_STOP 0x4U
#define FLAG_ALL (FLAG_REFRESH | FLAG_ACTION | FLAG_STOP)
#define WAIT_OR_CLEAR (SCE_EVENT_WAITOR | SCE_EVENT_WAITCLEAR)

/** Packed (action, generation) word for lock-free action dispatch. */
#define CMD_ACTION_MASK 0x3U
#define CMD_ACTION_NONE 0U
#define CMD_ACTION_CONNECT 1U
#define CMD_ACTION_DISCONNECT 2U
#define CMD_GEN_SHIFT 2U
#define CMD_GEN_MASK 0x3FFFFFFFU

static SceUID worker_flag = -1;
static SceUID worker_thread = -1;
static _Atomic bool worker_stop = false;
static _Atomic uint32_t pending_cmd = 0;

/** Single-writer (worker) / single-reader (shell main thread) seqlock state. */
static _Atomic uint32_t pub_seq = 0;
static BtRenderState pub_state;
static uint32_t pub_action_gen = 0;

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

/**
 * Fill `out` with the safe fallback state used when the kernel module cannot answer.
 *
 * @param out Destination state.
 */
static void fill_unavailable_state(BtRenderState* out) {
    sceClibMemset(out, 0, sizeof(*out));
    out->ui.bluetooth_on = false;
    out->ui.queue_kind = UI_QUEUE_NONE;
}

bool bt_state_query(BtRenderState* out) {
    if (out == NULL) {
        return false;
    }

    sceClibMemset(out, 0, sizeof(*out));

    // When bluetooth is off, ui_compute() only needs bluetooth_on == false: skip the SceBt scan.
    out->ui.bluetooth_on = kvqmbt_bluetooth_state();
    if (!out->ui.bluetooth_on) {
        return true;
    }

    // Check queue status before scanning paired devices: while the kernel queue is running, the UI
    // only displays the active queue mode, and skipping kvqmbt_get_paired_devices() avoids both
    // redundant SceBt calls and contention with the kernel queue's candidate scan.
    VqmbtQueueStatus queue;
    sceClibMemset(&queue, 0, sizeof(queue));
    int ret = kvqmbt_queue_status(&queue);
    if (ret >= 0 && queue.state == VQMBT_QUEUE_RUNNING) {
        out->ui.queue_kind = (queue.mode == VQMBT_QUEUE_MODE_DISCONNECT) ? UI_QUEUE_DISCONNECT : UI_QUEUE_CONNECT;
        return true;
    }
    out->ui.queue_kind = UI_QUEUE_NONE;

    VqmbtDeviceInfo devices[VQMBT_MAX_DEVICES];
    sceClibMemset(devices, 0, sizeof(devices));
    int count = kvqmbt_get_paired_devices(devices, VQMBT_MAX_DEVICES);
    if (count < 0) {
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

    return true;
}

/**
 * Publish a freshly queried snapshot through the lock-free seqlock.
 *
 * @param state Snapshot to publish.
 * @param action_gen Latest action generation completed before this snapshot was taken.
 */
static void publish_snapshot(const BtRenderState* state, uint32_t action_gen) {
    uint32_t seq = atomic_load_explicit(&pub_seq, memory_order_relaxed);
    atomic_store_explicit(&pub_seq, seq + 1U, memory_order_release);  // Odd: write in progress.
    atomic_thread_fence(memory_order_release);

    pub_state = *state;
    pub_action_gen = action_gen;

    atomic_thread_fence(memory_order_release);
    atomic_store_explicit(&pub_seq, seq + 2U, memory_order_release);  // Even: consistent snapshot.
}

/**
 * Background worker: runs queue-start syscalls and state queries off the shell main thread.
 *
 * Makes zero PAF calls and zero file-I/O calls so it can never stall SceShell.
 *
 * @param args Unused.
 * @param argp Unused.
 * @return 0 on exit.
 */
static int worker_main(SceSize args, void* argp) {
    (void)args;
    (void)argp;

    uint32_t completed_gen = 0;

    while (!atomic_load_explicit(&worker_stop, memory_order_acquire)) {
        unsigned int bits = 0;
        int ret = sceKernelWaitEventFlag(worker_flag, FLAG_ALL, WAIT_OR_CLEAR, &bits, NULL);
        if (ret < 0 || atomic_load_explicit(&worker_stop, memory_order_acquire) || (bits & FLAG_STOP) != 0U) {
            break;
        }

        // Loop while another action arrived during our previous query so clicks never sit waiting.
        do {
            uint32_t cmd = atomic_load_explicit(&pending_cmd, memory_order_acquire);
            while ((cmd & CMD_ACTION_MASK) != CMD_ACTION_NONE) {
                if (atomic_compare_exchange_weak_explicit(&pending_cmd, &cmd, cmd & ~CMD_ACTION_MASK,
                                                          memory_order_acq_rel, memory_order_acquire)) {
                    break;
                }
            }

            const uint32_t action = cmd & CMD_ACTION_MASK;
            if (action != CMD_ACTION_NONE) {
                const VqmbtQueueMode mode =
                    (action == CMD_ACTION_DISCONNECT) ? VQMBT_QUEUE_MODE_DISCONNECT : VQMBT_QUEUE_MODE_CONNECT;
                (void)kvqmbt_queue_start(mode);
                completed_gen = (cmd >> CMD_GEN_SHIFT) & CMD_GEN_MASK;
            }

            BtRenderState snapshot;
            if (!bt_state_query(&snapshot)) {
                fill_unavailable_state(&snapshot);
            }
            publish_snapshot(&snapshot, completed_gen);
        } while (!atomic_load_explicit(&worker_stop, memory_order_acquire) &&
                 (atomic_load_explicit(&pending_cmd, memory_order_acquire) & CMD_ACTION_MASK) != CMD_ACTION_NONE);
    }

    return 0;
}

bool bt_state_worker_start(void) {
    if (worker_thread >= 0) {
        return true;
    }

    atomic_store_explicit(&worker_stop, false, memory_order_release);

    worker_flag = sceKernelCreateEventFlag("vqmbt-ui-flag", 0, 0, NULL);
    if (worker_flag < 0) {
        return false;
    }

    worker_thread = sceKernelCreateThread("vqmbt-ui-worker", worker_main, WORKER_PRIORITY, WORKER_STACK_SIZE, 0, 0, NULL);
    if (worker_thread < 0) {
        sceKernelDeleteEventFlag(worker_flag);
        worker_flag = -1;
        return false;
    }

    int ret = sceKernelStartThread(worker_thread, 0, NULL);
    if (ret < 0) {
        sceKernelDeleteThread(worker_thread);
        worker_thread = -1;
        sceKernelDeleteEventFlag(worker_flag);
        worker_flag = -1;
        return false;
    }

    return true;
}

void bt_state_worker_stop(void) {
    if (worker_thread >= 0) {
        atomic_store_explicit(&worker_stop, true, memory_order_release);
        if (worker_flag >= 0) {
            sceKernelSetEventFlag(worker_flag, FLAG_STOP);
        }
        SceUInt timeout = WORKER_JOIN_TIMEOUT_US;
        sceKernelWaitThreadEnd(worker_thread, NULL, &timeout);
        sceKernelDeleteThread(worker_thread);
        worker_thread = -1;
    }
    if (worker_flag >= 0) {
        sceKernelDeleteEventFlag(worker_flag);
        worker_flag = -1;
    }
}

void bt_state_request_refresh(void) {
    if (worker_flag >= 0) {
        sceKernelSetEventFlag(worker_flag, FLAG_REFRESH);
    }
}

uint32_t bt_state_request_action(VqmbtQueueMode mode) {
    const uint32_t action = (mode == VQMBT_QUEUE_MODE_DISCONNECT) ? CMD_ACTION_DISCONNECT : CMD_ACTION_CONNECT;

    uint32_t old_cmd = atomic_load_explicit(&pending_cmd, memory_order_relaxed);
    uint32_t next_gen = 0;
    uint32_t new_cmd = 0;
    do {
        next_gen = (((old_cmd >> CMD_GEN_SHIFT) + 1U) & CMD_GEN_MASK);
        new_cmd = (next_gen << CMD_GEN_SHIFT) | action;
    } while (!atomic_compare_exchange_weak_explicit(&pending_cmd, &old_cmd, new_cmd, memory_order_acq_rel,
                                                    memory_order_relaxed));

    if (worker_flag >= 0) {
        sceKernelSetEventFlag(worker_flag, FLAG_ACTION);
    }
    return next_gen;
}

bool bt_state_try_get(BtRenderState* out, uint32_t* seq_out, uint32_t min_action_gen) {
    if (out == NULL || seq_out == NULL) {
        return false;
    }

    const uint32_t seq1 = atomic_load_explicit(&pub_seq, memory_order_acquire);
    if (seq1 == 0U || (seq1 & 1U) != 0U) {
        return false;
    }

    BtRenderState local = pub_state;
    const uint32_t action_gen = pub_action_gen;

    atomic_thread_fence(memory_order_acquire);
    const uint32_t seq2 = atomic_load_explicit(&pub_seq, memory_order_acquire);
    if (seq1 != seq2) {
        return false;
    }

    // Wrap-safe comparison: ignore snapshots taken before the latest queued button action ran.
    if ((int32_t)((action_gen - min_action_gen) << 2U) < 0) {
        return false;
    }

    *out = local;
    out->ui.first_connected_name = (out->ui.connected_count > 0) ? out->name : NULL;
    *seq_out = seq1;
    return true;
}
