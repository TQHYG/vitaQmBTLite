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
 * This thread is created by module_start but **sleeps through the whole shell boot** before doing
 * anything (QuickMenuReborn does the same with a 4 second delay). Anything this thread did earlier
 * -- kernel syscalls, log writes, locking a mutex -- hung SceShell at the boot logo.
 *
 * Once awake it only drains the kernel ring buffer and asks for a main thread poll. It never logs and
 * never touches PAF; all of that happens on the shell main thread.
 ******************************************************************************/

#include "kmod_event.h"

#include <psp2/kernel/clib.h>
#include <psp2/kernel/threadmgr.h>
#include <stdatomic.h>
#include <stdbool.h>

#include "log.h"

#define THREAD_PRIORITY 0x96 /* Higher value = lower priority. */
#define THREAD_STACK_SIZE 0x4000

static KmeCallback cb_on_start = NULL;
static KmeCallback cb_on_event_dropped = NULL;
static KmeCallbackEvent cb_on_event = NULL;
static KmeCallback cb_on_poll = NULL;
static SceUID uid_thread = -1;
static _Atomic bool run_thread = false;

/**
 * Drain the kernel ring buffer, forwarding events to the callback. No logging: this runs off the
 * shell main thread.
 */
static void fetch_events(void) {
    while (true) {
        VqmbtEvent event;
        sceClibMemset(&event, 0, sizeof(event));

        int ret = kvqmbt_read_event(&event, 1);
        if (ret == VQMBT_ERROR_CB_OVERFLOW) {
            if (cb_on_event_dropped != NULL) {
                cb_on_event_dropped();
            }
            continue;
        }
        if (ret <= 0) {
            break;
        }
        if (cb_on_event != NULL) {
            cb_on_event(&event);
        }
    }
}

/**
 * Event thread: sleeps through the shell boot, then polls the kernel module until asked to stop.
 *
 * @return Success always.
 */
static int event_thread(SceSize args, void* argp) {
    (void)args;
    (void)argp;

    // Stay completely out of the way while SceShell boots.
    sceKernelDelayThread(KMOD_EVENT_BOOT_DELAY_US);

    if (cb_on_start != NULL) {
        cb_on_start();
    }

    while (run_thread) {
        fetch_events();

        if (cb_on_poll != NULL) {
            cb_on_poll();
        }

        sceKernelDelayThread(KMOD_EVENT_POLL_INTERVAL_US);
    }

    return 0;
}

/**
 * Create a thread to handle events from the kernel module and start it.
 *
 * @param on_start Call this function from the thread once the boot delay elapsed.
 * @param on_event_dropped Call this function from the thread when dropped kernel events are detected.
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

    uid_thread = sceKernelCreateThread("vqmbt-kmod_event-event_thread", event_thread, THREAD_PRIORITY, THREAD_STACK_SIZE,
                                       0, SCE_KERNEL_THREAD_CPU_AFFINITY_MASK_DEFAULT, NULL);
    if (uid_thread < 0) {
        LOG_ERROR("sceKernelCreateThread returned error 0x%08X", uid_thread);
        return;
    }
    LOG_INFO("Event thread created (uid=0x%08X), sleeping %u ms through boot", uid_thread,
             (unsigned)(KMOD_EVENT_BOOT_DELAY_US / 1000));

    int ret = sceKernelStartThread(uid_thread, 0, NULL);
    if (ret < 0) {
        LOG_ERROR("sceKernelStartThread returned error 0x%08X", ret);
    }
}

/**
 * Shut down the running event-handling thread.
 */
void kmod_event_stop(void) {
    if (uid_thread < 0) {
        return;
    }

    run_thread = false;

    int ret = sceKernelWaitThreadEnd(uid_thread, NULL, NULL);
    LOG_DEBUG(0, "sceKernelWaitThreadEnd returned 0x%08X", ret);

    ret = sceKernelDeleteThread(uid_thread);
    LOG_DEBUG(0, "sceKernelDeleteThread returned 0x%08X", ret);

    uid_thread = -1;
}
