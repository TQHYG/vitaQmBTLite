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
 * @brief Main entrypoint of the user plugin.
 *
 * Nothing here runs during the shell boot except logging and a read-only look at SceShell. The only
 * thread starts by sleeping KMOD_EVENT_BOOT_DELAY_US, and every PAF call happens on the shell main
 * thread afterwards.
 *
 * VQMBT_VARIANT exists so one build can be bisected on hardware:
 *   0: module_start only (log + SceShell diagnostics)
 *   1: + the delayed thread, which just logs that it woke up and exits
 *   2: + kernel event polling and the Quick Menu row (the actual plugin)
 ******************************************************************************/

#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/threadmgr.h>
#include <stdbool.h>

#include "bt_state.h"
#include "kmod_event.h"
#include "log.h"
#include "logfile.h"
#include "quickmenu_row.h"
#include "sce_shell.h"
#include "vqmbt.h"

#ifndef VQMBT_VARIANT
#define VQMBT_VARIANT 2
#endif

#if VQMBT_VARIANT == 2
/**
 * Called by the kernel event thread once the boot delay elapsed.
 */
static void on_event_thread_start(void) { LOG_INFO("Boot delay elapsed, plugin is live"); }

/**
 * Called by the kernel event thread for every bluetooth event.
 *
 * Only touches an atomic flag: this is not the main thread.
 *
 * @param event Event details.
 */
static void on_event(const VqmbtEvent* event) {
    (void)event;
    bt_state_mark_dirty();
}

/**
 * Called by the kernel event thread when dropped events were detected.
 */
static void on_event_dropped(void) { bt_state_mark_dirty(); }

/**
 * Called by the kernel event thread once per idle cycle.
 */
static void on_poll(void) { quickmenu_row_request_poll(); }
#endif  // VQMBT_VARIANT == 2

#if VQMBT_VARIANT == 1
/**
 * Thread used by the "boot delay" variant: proves that a sleeping thread is harmless.
 *
 * @return Success always.
 */
static int boot_variant_thread(SceSize args, void* argp) {
    (void)args;
    (void)argp;

    sceKernelDelayThread(KMOD_EVENT_BOOT_DELAY_US);
    LOG_INFO("Boot delay elapsed (variant 1), thread exiting");
    return 0;
}
#endif  // VQMBT_VARIANT == 1

/**
 * Main entrypoint. Called when the module is started.
 *
 * The plugin must never stop SceShell from booting: every failure below is logged and swallowed.
 *
 * @param args The size of the arguments passed to the module.
 * @param argp A pointer to the arguments passed to the module.
 * @return SCE_KERNEL_START_SUCCESS on success, or an error code on failure.
 */
int module_start(SceSize args, const void* argp) {
    (void)args;
    (void)argp;

    logfile_init();
    LOG_INFO("Starting (ABI %d, variant %d)", VQMBT_ABI_VERSION, VQMBT_VARIANT);

    int ret = sce_shell_inspect();
    if (ret < 0) {
        LOG_ERROR("sce_shell_inspect returned error 0x%08X", ret);
    }

#if VQMBT_VARIANT >= 2
    kmod_event_start(on_event_thread_start, on_event_dropped, on_event, on_poll);
#elif VQMBT_VARIANT == 1
    SceUID uid = sceKernelCreateThread("vqmbt-boot_variant", boot_variant_thread, 0x96, 0x4000, 0,
                                       SCE_KERNEL_THREAD_CPU_AFFINITY_MASK_DEFAULT, NULL);
    if (uid < 0) {
        LOG_ERROR("sceKernelCreateThread returned error 0x%08X", uid);
    } else {
        LOG_INFO("Boot variant thread created (uid=0x%08X)", uid);
        ret = sceKernelStartThread(uid, 0, NULL);
        if (ret < 0) {
            LOG_ERROR("sceKernelStartThread returned error 0x%08X", ret);
        }
    }
#endif

    LOG_INFO("Started");

    return SCE_KERNEL_START_SUCCESS;
}

/**
 * Unloading entrypoint. Called when the module is stopped.
 *
 * @param args The size of the arguments passed to the module.
 * @param argp A pointer to the arguments passed to the module.
 * @return SCE_KERNEL_STOP_SUCCESS on success, or an error code on failure.
 */
int module_stop(SceSize args, const void* argp) {
    (void)args;
    (void)argp;

    LOG_INFO("Stopping");

#if VQMBT_VARIANT >= 2
    kmod_event_stop();
#endif

    LOG_INFO("Stopped");

    return SCE_KERNEL_STOP_SUCCESS;
}
