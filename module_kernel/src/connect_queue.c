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
 * @brief Serial "connect every paired device" queue.
 ******************************************************************************/

#include "connect_queue.h"

#include <psp2kern/kernel/cpu.h>
#include <psp2kern/kernel/sysclib.h>
#include <psp2kern/kernel/sysmem.h>
#include <psp2kern/kernel/threadmgr.h>
#include <sce_const.h>
#include <stdatomic.h>
#include <stdbool.h>

#include "bluetooth.h"
#include "bt_const.h"
#include "cq_logic.h"
#include "log.h"
#include "umod_callback.h"
#include "vqmbt.h"

#define THREAD_PRIORITY 0x96  // Higher value = lower priority.
#define THREAD_STACK_SIZE 0x2000

#define TICK_FLAG_BIT 0x1U  // Command/tick flag waking the worker.
#define BT_FLAG_BIT 0x1U    // Bluetooth result flag set by the event callback.
#define WAIT_OR_CLEAR (SCE_EVENT_WAITOR | SCE_EVENT_WAITCLEAR)

#define CONNECT_TIMEOUT_US (15 * 1000 * 1000)  // Per device. Matches Sony's own connect timeout closely enough.
#define CANCEL_POLL_US (100 * 1000)

// Result reported by the bluetooth event callback for the device being attempted.
typedef enum CqAttemptResult : int {
    CQ_ATTEMPT_NONE = 0,
    CQ_ATTEMPT_SUCCESS,
    CQ_ATTEMPT_FAILED,
} CqAttemptResult;

typedef struct CqDevice {
    unsigned int mac0;
    unsigned int mac1;
} CqDevice;

static CqDevice candidates[VQMBT_MAX_DEVICES];
static int candidate_count = 0;

static VqmbtQueueStatus status = {.state = VQMBT_QUEUE_IDLE};
static VqmbtQueueMode queue_mode = VQMBT_QUEUE_MODE_CONNECT;
static SceUID uid_mutex = -1;
static SceUID uid_tick_flag = -1;
static SceUID uid_bt_flag = -1;
static SceUID uid_thread = -1;

static _Atomic bool run_thread = false;
static _Atomic bool cancel_requested = false;

// Written by the bluetooth event callback, read by the worker thread.
static _Atomic unsigned int attempted_mac0 = 0;
static _Atomic unsigned int attempted_mac1 = 0;
static _Atomic int attempt_result = CQ_ATTEMPT_NONE;

/**
 * Lock the queue state.
 */
static void lock(void) {
    if (uid_mutex >= 0) {
        ksceKernelLockMutex(uid_mutex, 1, NULL);
    }
}

/**
 * Unlock the queue state.
 */
static void unlock(void) {
    if (uid_mutex >= 0) {
        ksceKernelUnlockMutex(uid_mutex, 1);
    }
}

/**
 * Emit an event towards the user module, ignoring failures (the UI is optional).
 *
 * @param id Event ID.
 * @param arg0 First payload word.
 * @param arg1 Second payload word.
 * @param arg2 Third payload word.
 */
static void emit(VqmbtEventId id, unsigned int arg0, unsigned int arg1, unsigned int arg2) {
    VqmbtEvent event = {.id = id, .arg0 = arg0, .arg1 = arg1, .arg2 = arg2};
    int ret = umod_cb_emit_event(&event);
    if (ret < 0) {
        LOG_ERROR("umod_cb_emit_event(id=%d) returned error 0x%08X", id, ret);
    }
}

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
 * Collect the devices worth attempting for the current mode.
 *
 * @return Number of candidates.
 */
static int build_candidates(void) {
    // Refuse to plan anything while bluetooth is off: ksceBtStartConnect() would fail anyway.
    if (!kvqmbt_bluetooth_state()) {
        LOG_INFO("Bluetooth is off, nothing to plan");
        lock();
        status.total = 0;
        status.done = 0;
        status.connected = 0;
        status.failed = 0;
        status.skipped = 0;
        status.cur_mac0 = 0;
        status.cur_mac1 = 0;
        unlock();
        return 0;
    }

    VqmbtDeviceInfo devices[VQMBT_MAX_DEVICES];
    int count = kvqmbt_internal_scan(devices, VQMBT_MAX_DEVICES);
    if (count < 0) {
        LOG_ERROR("kvqmbt_internal_scan returned error 0x%08X", count);
        return 0;
    }

    const bool disconnect = (queue_mode == VQMBT_QUEUE_MODE_DISCONNECT);
    int num = 0;
    int skipped = 0;
    for (int idx = 0; idx < count && num < VQMBT_MAX_DEVICES; idx++) {
        int wanted = 0;
        if (disconnect) {
            wanted = (int)is_linked((int)devices[idx].state);
        } else {
            wanted = (int)(cq_verdict((int)devices[idx].state) == CQ_VERDICT_TRY);
        }
        if (wanted != 0) {
            candidates[num].mac0 = devices[idx].mac0;
            candidates[num].mac1 = devices[idx].mac1;
            num++;
        } else {
            skipped++;
        }
    }

    lock();
    status.total = num;
    status.skipped = skipped;
    status.done = 0;
    status.connected = 0;
    status.failed = 0;
    status.cur_mac0 = 0;
    status.cur_mac1 = 0;
    unlock();

    LOG_INFO("Queue planned (%s): %d to try, %d skipped", disconnect ? "disconnect" : "connect", num, skipped);
    return num;
}

/**
 * Wait for the bluetooth event callback to report the result of the current attempt.
 *
 * @return The attempt result, or CQ_ATTEMPT_NONE on timeout/cancel.
 */
static CqAttemptResult wait_attempt_result(void) {
    SceUInt timeout = CONNECT_TIMEOUT_US;
    unsigned int bits = 0;
    int ret = ksceKernelWaitEventFlag(uid_bt_flag, BT_FLAG_BIT, WAIT_OR_CLEAR, &bits, &timeout);
    if (ret < 0) {
        LOG_WARN("ksceKernelWaitEventFlag returned error 0x%08X (timeout)", ret);
        return CQ_ATTEMPT_NONE;
    }

    return (CqAttemptResult)atomic_exchange(&attempt_result, CQ_ATTEMPT_NONE);
}

/**
 * Connect one device, waiting for the asynchronous result.
 *
 * @param device Device to connect.
 * @return Attempt result.
 */
static CqAttemptResult attempt_connect(const CqDevice* device) {
    int retries = 0;
    while (true) {
        if (cancel_requested) {
            LOG_INFO("Queue cancelled while connecting");
            return CQ_ATTEMPT_NONE;
        }
        if (!kvqmbt_bluetooth_state()) {
            LOG_INFO("Bluetooth turned off, dropping the remaining devices");
            cancel_requested = true;
            return CQ_ATTEMPT_NONE;
        }

        int ret = ksceBtStartConnect(device->mac0, device->mac1);
        switch (cq_classify_start(ret)) {
            case CQ_START_QUEUED: {
                const CqAttemptResult result = wait_attempt_result();
                if (result != CQ_ATTEMPT_NONE) {
                    return result;
                }
                if (cancel_requested) {
                    LOG_INFO("Queue cancelled while waiting for mac0=0x%08X", device->mac0);
                    return CQ_ATTEMPT_NONE;
                }
                // Timed out: count it as a failure and make sure the stack is not left half-open.
                LOG_WARN("Connect timed out for mac0=0x%08X mac1=0x%08X", device->mac0, device->mac1);
                ksceBtStartDisconnect(device->mac0, device->mac1);
                return CQ_ATTEMPT_FAILED;
            }

            case CQ_START_RETRY_BUSY:
                if (!cq_can_retry_busy(retries)) {
                    LOG_WARN("ksceBtStartConnect still busy, skipping mac0=0x%08X", device->mac0);
                    return CQ_ATTEMPT_NONE;
                }
                retries++;
                LOG_DEBUG(0, "ksceBtStartConnect busy, retry %d/%d", retries, CQ_BUSY_RETRIES);
                ksceKernelDelayThread(CQ_BUSY_BACKOFF_US);
                break;

            case CQ_START_SKIP_NOT_CONNECTABLE:
                LOG_INFO("Device only accepts device-initiated connections, skipping mac0=0x%08X", device->mac0);
                return CQ_ATTEMPT_NONE;

            case CQ_START_FAILED:
            default:
                LOG_ERROR("ksceBtStartConnect failed with 0x%08X for mac0=0x%08X", ret, device->mac0);
                return CQ_ATTEMPT_FAILED;
        }
    }
}

/**
 * Disconnect one device, waiting for the asynchronous result.
 *
 * @param device Device to disconnect.
 * @return Attempt result.
 */
static CqAttemptResult attempt_disconnect(const CqDevice* device) {
    if (cancel_requested) {
        return CQ_ATTEMPT_NONE;
    }
    if (!kvqmbt_bluetooth_state()) {
        LOG_INFO("Bluetooth turned off, dropping the remaining devices");
        cancel_requested = true;
        return CQ_ATTEMPT_NONE;
    }

    int ret = ksceBtStartDisconnect(device->mac0, device->mac1);
    if (ret < 0) {
        LOG_ERROR("ksceBtStartDisconnect failed with 0x%08X for mac0=0x%08X", ret, device->mac0);
        return CQ_ATTEMPT_FAILED;
    }

    const CqAttemptResult result = wait_attempt_result();
    if (result != CQ_ATTEMPT_NONE) {
        return result;
    }
    if (cancel_requested) {
        LOG_INFO("Queue cancelled while waiting for mac0=0x%08X", device->mac0);
        return CQ_ATTEMPT_NONE;
    }

    LOG_WARN("Disconnect timed out for mac0=0x%08X mac1=0x%08X", device->mac0, device->mac1);
    return CQ_ATTEMPT_FAILED;
}

/**
 * Attempt to handle one device, then account for the result.
 *
 * @param device Device to handle.
 */
static void attempt_device(const CqDevice* device) {
    const bool disconnect = (queue_mode == VQMBT_QUEUE_MODE_DISCONNECT);
    LOG_INFO("%s mac0=0x%08X mac1=0x%08X", disconnect ? "Disconnecting" : "Connecting", device->mac0, device->mac1);

    lock();
    status.cur_mac0 = device->mac0;
    status.cur_mac1 = device->mac1;
    unlock();

    atomic_store(&attempted_mac0, device->mac0);
    atomic_store(&attempted_mac1, device->mac1);
    atomic_store(&attempt_result, CQ_ATTEMPT_NONE);
    // ksceKernelClearEventFlag() masks bits with AND (`bits &= pattern`), so clearing BT_FLAG_BIT
    // requires passing the inverted bitmask (`~BT_FLAG_BIT`), not `0xFFFFFFFF`.
    ksceKernelClearEventFlag(uid_bt_flag, ~BT_FLAG_BIT);

    CqAttemptResult result = CQ_ATTEMPT_FAILED;
    if (disconnect) {
        result = attempt_disconnect(device);
    } else {
        result = attempt_connect(device);
    }

    atomic_store(&attempted_mac0, 0);
    atomic_store(&attempted_mac1, 0);

    lock();
    status.done++;
    switch (result) {
        case CQ_ATTEMPT_SUCCESS:
            status.connected++;
            break;
        case CQ_ATTEMPT_FAILED:
            status.failed++;
            break;
        case CQ_ATTEMPT_NONE:
        default:
            status.skipped++;
            break;
    }
    status.cur_mac0 = 0;
    status.cur_mac1 = 0;
    VqmbtQueueStatus snapshot = status;
    unlock();

    emit(VQMBT_EVENT_QUEUE_PROGRESS, (unsigned int)snapshot.done, (unsigned int)snapshot.total,
         (unsigned int)snapshot.connected);
}

/**
 * Walk the whole candidate list once.
 */
static void run_queue(void) {
    if (cancel_requested) {
        lock();
        status.state = VQMBT_QUEUE_CANCELLED;
        VqmbtQueueStatus snapshot = status;
        unlock();
        emit(VQMBT_EVENT_QUEUE_DONE, 0, 0, (unsigned int)snapshot.skipped);
        LOG_INFO("Queue cancelled before starting");
        return;
    }

    candidate_count = build_candidates();

    if (candidate_count == 0) {
        lock();
        if (cancel_requested) {
            status.state = VQMBT_QUEUE_CANCELLED;
        } else {
            status.state = VQMBT_QUEUE_DONE;
        }
        VqmbtQueueStatus snapshot = status;
        unlock();
        emit(VQMBT_EVENT_QUEUE_DONE, 0, 0, (unsigned int)snapshot.skipped);
        LOG_INFO("Queue finished: nothing to connect");
        return;
    }

    for (int idx = 0; idx < candidate_count; idx++) {
        if (cancel_requested || !run_thread) {
            break;
        }
        attempt_device(&candidates[idx]);
    }

    lock();
    if (cancel_requested) {
        status.state = VQMBT_QUEUE_CANCELLED;
    } else {
        status.state = VQMBT_QUEUE_DONE;
    }
    VqmbtQueueStatus snapshot = status;
    unlock();

    emit(VQMBT_EVENT_QUEUE_DONE, (unsigned int)snapshot.connected, (unsigned int)snapshot.failed,
         (unsigned int)snapshot.skipped);
    LOG_INFO("Queue finished: state=%d connected=%d failed=%d skipped=%d", snapshot.state, snapshot.connected,
             snapshot.failed, snapshot.skipped);
    candidate_count = 0;
}

/**
 * Worker thread: waits for a start command, then walks the device list.
 *
 * @return Success always.
 */
static int queue_thread(SceSize args, void* argp) {
    (void)args;
    (void)argp;

    LOG_DEBUG(0, "Thread started");

    while (run_thread) {
        unsigned int bits = 0;
        int ret = ksceKernelWaitEventFlag(uid_tick_flag, TICK_FLAG_BIT, WAIT_OR_CLEAR, &bits, NULL);
        if (ret < 0) {
            LOG_ERROR("ksceKernelWaitEventFlag returned error 0x%08X", ret);
            ksceKernelDelayThread(CANCEL_POLL_US);
            continue;
        }
        if (!run_thread) {
            break;
        }

        run_queue();
    }

    LOG_DEBUG(0, "Thread exiting");
    return 0;
}

/**
 * Create the queue's synchronization primitives and worker thread.
 *
 * @return 0 on success, negative on error.
 */
int cq_start(void) {
    if (uid_thread >= 0) {
        return 0;
    }

    uid_tick_flag = ksceKernelCreateEventFlag("vqmbt-cq-tick", 0, 0, NULL);
    if (uid_tick_flag < 0) {
        LOG_ERROR("ksceKernelCreateEventFlag(tick) returned error 0x%08X", uid_tick_flag);
        return VQMBT_ERROR_KERNEL_SIDE;
    }
    uid_bt_flag = ksceKernelCreateEventFlag("vqmbt-cq-bt", 0, 0, NULL);
    if (uid_bt_flag < 0) {
        LOG_ERROR("ksceKernelCreateEventFlag(bt) returned error 0x%08X", uid_bt_flag);
        return VQMBT_ERROR_KERNEL_SIDE;
    }
    // Initial lock count 0 = created unlocked (1 would create it locked by the calling thread).
    uid_mutex = ksceKernelCreateMutex("vqmbt-cq-mutex", 0, 0, NULL);
    if (uid_mutex < 0) {
        LOG_ERROR("ksceKernelCreateMutex returned error 0x%08X", uid_mutex);
        return VQMBT_ERROR_KERNEL_SIDE;
    }

    run_thread = true;
    uid_thread = ksceKernelCreateThread("vqmbt-cq-thread", queue_thread, THREAD_PRIORITY, THREAD_STACK_SIZE, 0,
                                        SCE_KERNEL_THREAD_CPU_AFFINITY_MASK_DEFAULT, NULL);
    if (uid_thread < 0) {
        LOG_ERROR("ksceKernelCreateThread returned error 0x%08X", uid_thread);
        return VQMBT_ERROR_KERNEL_SIDE;
    }

    int ret = ksceKernelStartThread(uid_thread, 0, NULL);
    if (ret < 0) {
        LOG_ERROR("ksceKernelStartThread returned error 0x%08X", ret);
        return VQMBT_ERROR_KERNEL_SIDE;
    }

    return 0;
}

/**
 * Stop the worker thread and release the queue's resources.
 *
 * @return 0 on success, negative on error.
 */
int cq_stop(void) {
    if (uid_thread >= 0) {
        run_thread = false;
        cancel_requested = true;
        ksceKernelSetEventFlag(uid_tick_flag, TICK_FLAG_BIT);
        ksceKernelSetEventFlag(uid_bt_flag, BT_FLAG_BIT);

        int ret = ksceKernelWaitThreadEnd(uid_thread, NULL, NULL);
        if (ret < 0) {
            LOG_ERROR("ksceKernelWaitThreadEnd returned error 0x%08X", ret);
        }
        ksceKernelDeleteThread(uid_thread);
        uid_thread = -1;
    }

    if (uid_mutex >= 0) {
        ksceKernelDeleteMutex(uid_mutex);
        uid_mutex = -1;
    }
    if (uid_bt_flag >= 0) {
        ksceKernelDeleteEventFlag(uid_bt_flag);
        uid_bt_flag = -1;
    }
    if (uid_tick_flag >= 0) {
        ksceKernelDeleteEventFlag(uid_tick_flag);
        uid_tick_flag = -1;
    }

    return 0;
}

/**
 * Report one bluetooth event to the running queue.
 *
 * @param event Event read by bt_event.c.
 */
void cq_on_bt_event(const SceBtEvent* event) {
    if (!run_thread || event == NULL) {
        return;
    }

    const unsigned int mac0 = atomic_load(&attempted_mac0);
    const unsigned int mac1 = atomic_load(&attempted_mac1);
    if (mac0 == 0 || mac0 != event->mac0 || mac1 != event->mac1) {
        return;
    }

    const bool disconnect = (queue_mode == VQMBT_QUEUE_MODE_DISCONNECT);

    switch (event->id) {
        case VQMBT_SCE_BT_EVENT_CONNECT_RESULT:
            if (disconnect) {
                break;
            }
            // unk1 == 0 is success; every other status (timeout, refused, aborted...) is a failure.
            atomic_store(&attempt_result, event->unk1 == 0x00 ? CQ_ATTEMPT_SUCCESS : CQ_ATTEMPT_FAILED);
            ksceKernelSetEventFlag(uid_bt_flag, BT_FLAG_BIT);
            break;

        case VQMBT_SCE_BT_EVENT_DISCONNECT:
            // A disconnect event completes a disconnect request, and fails a connect request.
            atomic_store(&attempt_result, disconnect ? CQ_ATTEMPT_SUCCESS : CQ_ATTEMPT_FAILED);
            ksceKernelSetEventFlag(uid_bt_flag, BT_FLAG_BIT);
            break;

        default:
            break;
    }
}

/**
 * Abort the running queue, if any.
 */
void cq_abort(void) {
    if (!run_thread) {
        return;
    }

    lock();
    const bool running = (status.state == VQMBT_QUEUE_RUNNING);
    if (running) {
        cancel_requested = true;
    }
    unlock();

    if (!running) {
        return;
    }

    // Only wake wait_attempt_result(); never set uid_tick_flag here, which would start a new
    // queue run when the worker is idle.
    ksceKernelSetEventFlag(uid_bt_flag, BT_FLAG_BIT);
}

/**
 * Syscall: start one run of the queue.
 *
 * @param mode Connect or disconnect every candidate device.
 * @return 0 when a run was queued, VQMBT_ERROR_QUEUE_RUNNING if one is already active,
 *         VQMBT_ERROR_BLUETOOTH_OFF if bluetooth is disabled, negative error otherwise.
 */
int kvqmbt_queue_start(VqmbtQueueMode mode) {
    if (mode != VQMBT_QUEUE_MODE_CONNECT && mode != VQMBT_QUEUE_MODE_DISCONNECT) {
        return VQMBT_ERROR_INVALID_ARGUMENT;
    }
    if (!run_thread || uid_tick_flag < 0) {
        LOG_ERROR("Queue is not initialised");
        return VQMBT_ERROR_NOT_READY;
    }

    lock();
    bool running = (status.state == VQMBT_QUEUE_RUNNING);
    unlock();
    if (running) {
        LOG_WARN("Queue already running");
        return VQMBT_ERROR_QUEUE_RUNNING;
    }

    if (!kvqmbt_bluetooth_state()) {
        LOG_WARN("Bluetooth is disabled, refusing to start the queue");
        return VQMBT_ERROR_BLUETOOTH_OFF;
    }

    lock();
    if (status.state == VQMBT_QUEUE_RUNNING) {
        unlock();
        LOG_WARN("Queue already running");
        return VQMBT_ERROR_QUEUE_RUNNING;
    }
    queue_mode = mode;
    cancel_requested = false;
    status.state = VQMBT_QUEUE_RUNNING;
    status.mode = mode;
    status.total = 0;
    status.done = 0;
    status.connected = 0;
    status.failed = 0;
    status.skipped = 0;
    status.cur_mac0 = 0;
    status.cur_mac1 = 0;
    unlock();

    int ret = ksceKernelSetEventFlag(uid_tick_flag, TICK_FLAG_BIT);
    if (ret < 0) {
        LOG_ERROR("ksceKernelSetEventFlag returned error 0x%08X", ret);
        lock();
        status.state = VQMBT_QUEUE_IDLE;
        unlock();
        return VQMBT_ERROR_KERNEL_SIDE;
    }

    LOG_INFO("Queue started (mode=%d)", mode);
    return 0;
}

/**
 * Syscall: cancel the running queue.
 *
 * @return 0 on success.
 */
int kvqmbt_queue_cancel(void) {
    cq_abort();
    return 0;
}

/**
 * Syscall: copy the current queue status into user space.
 *
 * @param status_out User-space pointer to a VqmbtQueueStatus record.
 * @return 0 on success, negative on error.
 */
int kvqmbt_queue_status(VqmbtQueueStatus* status_out) {
    if (status_out == NULL) {
        return VQMBT_ERROR_INVALID_ARGUMENT;
    }

    lock();
    VqmbtQueueStatus snapshot = status;
    unlock();

    int ret = ksceKernelCopyToUser(status_out, &snapshot, sizeof(snapshot));
    if (ret < 0) {
        LOG_ERROR("ksceKernelCopyToUser returned error 0x%08X", ret);
        return VQMBT_ERROR_KERNEL_SIDE;
    }

    return 0;
}

/**
 * Syscall: query just the queue state (cheap, no copy to user).
 *
 * @return Current queue state.
 */
VqmbtQueueState kvqmbt_queue_state(void) {
    lock();
    VqmbtQueueState state = status.state;
    unlock();

    return state;
}
