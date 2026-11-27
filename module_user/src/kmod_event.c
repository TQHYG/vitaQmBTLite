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
 * @brief Listen for and handle events emitted by the kernel module.
 *
 * The ring buffer is polled instead of waiting on a kernel-created event flag: wrapping a kernel
 * event flag into this process needs ksceKernelCreateUserUid(), which hung SceShell when called
 * during boot. One syscall per idle cycle costs nothing.
 ******************************************************************************/

#include "kmod_event.h"

#include <psp2/kernel/clib.h>
#include <psp2/kernel/error.h>
#include <psp2/kernel/threadmgr.h>
#include <stdatomic.h>
#include <stdbool.h>

#include "log.h"
#include "vqmbt.h"

#define THREAD_PRIORITY 0x96 /* Higher value = lower priority. */
#define THREAD_STACK_SIZE 0x4000
#define POLL_INTERVAL_US (200 * 1000)

static KmeCallback cb_on_start = NULL;
static KmeCallback cb_on_event_dropped = NULL;
static KmeCallbackEvent cb_on_event = NULL;
static KmeCallback cb_on_poll = NULL;
static SceUID uid_thread = -1;
static _Atomic bool run_thread = false;

/**
 * Retrieve events from the kernel module's ring buffer via syscall and pass them to the event callback.
 */
static void fetch_events(void) {
    while (true) {
        VqmbtEvent event;
        sceClibMemset(&event, 0, sizeof(event));

        // Fetch event data.
        int ret = kvqmbt_read_event(&event, 1);

        // Handle errors.
        if (ret == VQMBT_ERROR_CB_OVERFLOW) {
            LOG_WARN("kvqmbt_read_event reported dropped events");
            if (cb_on_event_dropped == NULL) {
                LOG_ERROR("cb_on_event_dropped is null");
            } else {
                cb_on_event_dropped();
            }
            continue;
        }
        if (ret < 0) {
            LOG_ERROR("kvqmbt_read_event returned error 0x%08X", ret);
            break;
        }

        // Handle no more events to read.
        if (ret == 0) {
            break;
        }

        // Continue in handler.
        if (cb_on_event == NULL) {
            LOG_ERROR("cb_on_event is null");
        } else {
            cb_on_event(&event);
        }
    }
}

/**
 * Event thread that polls the kernel module for bluetooth events until asked to stop.
 *
 * @return Success always.
 */
static int event_thread(SceSize args, void* argp) {
    (void)args;
    (void)argp;

    LOG_DEBUG(0, "Thread started");

    // Run the on_start function if passed.
    if (cb_on_start == NULL) {
        LOG_ERROR("cb_on_start is null");
    } else {
        cb_on_start();
    }

    // Run until thread is stopped.
    while (run_thread) {
        fetch_events();

        if (cb_on_poll == NULL) {
            LOG_ERROR("cb_on_poll is null");
            break;
        }
        cb_on_poll();

        sceKernelDelayThread(POLL_INTERVAL_US);
    }

    LOG_DEBUG(0, "Thread exiting");

    return 0;
}

/**
 * Create a thread to handle events from the kernel module and start it.
 *
 * @param on_start Call this function from the thread when it starts.
 * @param on_event_dropped Call this function from the thread when dropped/missed kernel events are detected.
 * @param on_event Call this function from the thread when an event is detected.
 * @param on_poll Call this function from the thread once per idle cycle.
 */
void kmod_event_start(KmeCallback on_start, KmeCallback on_event_dropped, KmeCallbackEvent on_event,
                      KmeCallback on_poll) {
    if (uid_thread >= 0) {
        return;
    }

    cb_on_start = on_start;
    cb_on_event_dropped = on_event_dropped;
    cb_on_event = on_event;
    cb_on_poll = on_poll;
    run_thread = true;

    // Create the thread.
    uid_thread = sceKernelCreateThread("vqmbt-kmod_event-event_thread", event_thread, THREAD_PRIORITY, THREAD_STACK_SIZE,
                                       0, SCE_KERNEL_THREAD_CPU_AFFINITY_MASK_DEFAULT, NULL);
    if (uid_thread < 0) {
        LOG_ERROR("sceKernelCreateThread returned error 0x%08X", uid_thread);
        return;
    }
    LOG_DEBUG(0, "sceKernelCreateThread returned 0x%08X", uid_thread);

    // Start the thread.
    int ret = sceKernelStartThread(uid_thread, 0, NULL);
    LOG_DEBUG(0, "sceKernelStartThread returned 0x%08X", ret);
}

/**
 * Shut down the running event-handling thread.
 */
void kmod_event_stop(void) {
    if (uid_thread < 0) {
        return;
    }

    // Tell the thread to stop.
    run_thread = false;

    // Wait for thread to stop.
    int ret = sceKernelWaitThreadEnd(uid_thread, NULL, NULL);
    LOG_DEBUG(0, "sceKernelWaitThreadEnd returned 0x%08X", ret);

    // Delete the thread.
    ret = sceKernelDeleteThread(uid_thread);
    LOG_DEBUG(0, "sceKernelDeleteThread returned 0x%08X", ret);

    uid_thread = -1;
}
