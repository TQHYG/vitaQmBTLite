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
 * VQMBT_STAGE (see sce_shell.c) decides how much boots up, so a single build can be bisected on
 * hardware:
 *   0: read-only SceShell diagnostics, nothing else
 *   1: + kernel event polling thread
 *   2: + hook that only counts invocations
 *   3: + the Quick Menu row (the real plugin)
 ******************************************************************************/

#include <psp2/kernel/modulemgr.h>
#include <stdbool.h>
#include <stdint.h>

#include "bt_state.h"
#include "i18n.h"
#include "kmod_event.h"
#include "log.h"
#include "logfile.h"
#include "quickmenu_row.h"
#include "sce_shell.h"

#ifndef VQMBT_STAGE
#define VQMBT_STAGE 3
#endif

#if VQMBT_STAGE >= 1
/**
 * Called by the kernel event thread when dropped events were detected.
 *
 * Events are lost, so the cached snapshot may be stale: rebuild it from scratch.
 */
static void on_event_dropped(void) {
    LOG_WARN("Dropped bluetooth events detected, resyncing");
    bt_state_refresh();
    quickmenu_row_request_refresh();
}

/**
 * Called by the kernel event thread for every bluetooth event.
 *
 * @param event Event details.
 */
static void on_event(const VqmbtEvent* event) {
    LOG_DEBUG(0, "Event id=%d mac0=0x%08X mac1=0x%08X args=(%u,%u,%u)", event->id, event->mac0, event->mac1, event->arg0,
              event->arg1, event->arg2);

    bt_state_on_event(event);
    quickmenu_row_request_refresh();
}

/**
 * Called by the kernel event thread before it starts polling.
 */
static void on_event_thread_start(void) {
    bt_state_refresh();
    quickmenu_row_request_refresh();
}

/**
 * Called by the kernel event thread once per idle cycle.
 *
 * This is the only place that reacts to the SceShell hook: the hook itself must not touch PAF.
 */
static void on_poll(void) {
    void* parent = NULL;
    if (!sce_shell_take_hook_notification(&parent)) {
        return;
    }

#if VQMBT_STAGE >= 3
    quickmenu_row_on_quick_menu_ready(parent);
    quickmenu_row_request_refresh();
#else
    // Stage 2 stops here: it only proves the hook fires (and with which widget) without touching PAF.
    LOG_INFO("Hook fired (stage %d), parent=0x%08X", VQMBT_STAGE, (unsigned int)(uintptr_t)parent);
#endif
}
#endif  // VQMBT_STAGE >= 1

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

    // Initialize logging.
    logfile_init();
    LOG_INFO("Starting (ABI %d, stage %d)", VQMBT_ABI_VERSION, VQMBT_STAGE);

    // Hook SceShell (stage >= 2) and log the diagnostics that let us verify the call site.
    int ret = sce_shell_start();
    if (ret < 0) {
        LOG_ERROR("sce_shell_start returned error 0x%08X", ret);
    }

#if VQMBT_STAGE >= 1
    // Localization (reads the registry: skipped in diagnostic stage 0).
    i18n_init();

    // Cached bluetooth state shared with the UI.
    ret = bt_state_start();
    if (ret < 0) {
        LOG_ERROR("bt_state_start returned error 0x%08X", ret);
    }

    // Listen for bluetooth events from the kernel module and react to the Quick Menu hook.
    kmod_event_start(on_event_thread_start, on_event_dropped, on_event, on_poll);
#endif  // VQMBT_STAGE >= 1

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

    bool failed = false;

    LOG_INFO("Stopping");

#if VQMBT_STAGE >= 1
    kmod_event_stop();
#endif

    int ret = sce_shell_stop();
    if (ret < 0) {
        LOG_ERROR("sce_shell_stop returned error 0x%08X", ret);
        failed = true;
    }

#if VQMBT_STAGE >= 1
    bt_state_stop();
#endif

    LOG_INFO("Stopped");

    // NOLINTNEXTLINE(readability-implicit-bool-conversion) TODO remove https://github.com/llvm/llvm-project/issues/195604
    return failed ? SCE_KERNEL_STOP_FAIL : SCE_KERNEL_STOP_SUCCESS;
}
