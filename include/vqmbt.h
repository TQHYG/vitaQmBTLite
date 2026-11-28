/*
This file is part of vitaQmBTLite.
Copyright © 2026 Robpol86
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
 * @brief Cross-module interface exposed by the kernel module.
 *
 * This header is the whole ABI between module_kernel (syscall provider) and module_user (caller).
 * Both modules are always built and shipped together, so bumping VQMBT_ABI_VERSION is enough to
 * signal an incompatible change.
 ******************************************************************************/

#ifndef VQMBT_H
#define VQMBT_H

#include <psp2common/types.h>
#include <stdbool.h>

#include "sce_const.h"

#define VQMBT_ABI_VERSION 3
#define VQMBT_MAX_DEVICES 8  // Maximum number of bluetooth devices supported by the plugin.

// Error codes.
typedef enum VqmbtError : int {
    VQMBT_ERROR_INVALID_ARGUMENT = (int)0x80690001,  // Arbitrary first value.
    VQMBT_ERROR_KERNEL_SIDE,
    VQMBT_ERROR_KERNEL_SIDE_NOT_CONNECTABLE,
    VQMBT_ERROR_KERNEL_SIDE_BUSY,
    VQMBT_ERROR_CB_OVERFLOW,
    VQMBT_ERROR_NOT_READY,
    VQMBT_ERROR_BLUETOOTH_OFF,
    VQMBT_ERROR_QUEUE_RUNNING,
    VQMBT_ERROR_GENERAL_FAILURE,
} VqmbtError;

// Device info.
typedef struct VqmbtDeviceInfo {
    char name[VQMBT_SCE_DEVICE_NAME_MAX];
    unsigned int mac0;
    unsigned int mac1;
    VqmbtInferredDevState state;
} VqmbtDeviceInfo;

// What the background queue does.
typedef enum VqmbtQueueMode : int {
    VQMBT_QUEUE_MODE_CONNECT = 0,     // connect every paired, currently disconnected device
    VQMBT_QUEUE_MODE_DISCONNECT = 1,  // disconnect every currently connected device
} VqmbtQueueMode;

// State of the background queue.
typedef enum VqmbtQueueState : int {
    VQMBT_QUEUE_IDLE = 0,   // Never started, or reset after a finished run.
    VQMBT_QUEUE_RUNNING,    // Worker thread is walking the device list.
    VQMBT_QUEUE_DONE,       // Finished (successfully or not).
    VQMBT_QUEUE_CANCELLED,  // Aborted (bluetooth turned off, or explicit cancel).
} VqmbtQueueState;

typedef struct VqmbtQueueStatus {
    VqmbtQueueState state;
    VqmbtQueueMode mode;    // What the current/last run was asked to do.
    int total;              // Devices we are going to try.
    int done;               // Devices already handled.
    int connected;          // Attempts that succeeded (connected or disconnected).
    int failed;             // Attempts that failed or timed out.
    int skipped;            // Devices skipped (already connected, not connectable, busy...).
    unsigned int cur_mac0;  // Device currently being handled (both 0 when idle).
    unsigned int cur_mac1;
} VqmbtQueueStatus;

// Inter-module events.
typedef enum VqmbtEventId : unsigned int {
    VQMBT_EVENT_NONE = 0,
    VQMBT_EVENT_DROPPED_EVENTS,
    VQMBT_EVENT_BLUETOOTH_ENABLED,
    VQMBT_EVENT_BLUETOOTH_DISABLED,
    VQMBT_EVENT_DEVICE_ADDED_REMOVED_CONNECTING,
    VQMBT_EVENT_DEVICE_DISCONNECTED,
    VQMBT_EVENT_DEVICE_CONNECT_SUCCESS,
    VQMBT_EVENT_DEVICE_CONNECT_FAILED,
    VQMBT_EVENT_DEVICE_CONNECT_ABORTED,
    VQMBT_EVENT_DEVICE_CONNECT_CANCELLED,
    VQMBT_EVENT_QUEUE_PROGRESS,  // arg0=done arg1=total arg2=connected
    VQMBT_EVENT_QUEUE_DONE,      // arg0=connected arg1=failed arg2=skipped
} VqmbtEventId;

typedef struct VqmbtEvent {
    VqmbtEventId id;
    unsigned int mac0;
    unsigned int mac1;
    unsigned int arg0;
    unsigned int arg1;
    unsigned int arg2;
} VqmbtEvent;

// bluetooth.c syscalls.
VqmbtInferredDevState kvqmbt_device_state(unsigned int mac0, unsigned int mac1);
int kvqmbt_connect_device(unsigned int mac0, unsigned int mac1);
int kvqmbt_disconnect_device(unsigned int mac0, unsigned int mac1);
int kvqmbt_get_paired_devices(VqmbtDeviceInfo* info, int info_size);
bool kvqmbt_bluetooth_state(void);

// connect_queue.c syscalls.
int kvqmbt_queue_start(VqmbtQueueMode mode);
int kvqmbt_queue_cancel(void);
int kvqmbt_queue_status(VqmbtQueueStatus* status_out);
VqmbtQueueState kvqmbt_queue_state(void);

// umod_callback.c syscalls.
int kvqmbt_read_event(VqmbtEvent* event, int num_events);

#endif  // VQMBT_H
