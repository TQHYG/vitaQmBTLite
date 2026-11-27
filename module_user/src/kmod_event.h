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
 * @brief Start and stop the kernel module event handling thread.
 ******************************************************************************/

#ifndef KMOD_EVENT_H
#define KMOD_EVENT_H

#include "vqmbt.h"

/**
 * How long the event thread sleeps before touching anything.
 *
 * SceShell must finish booting first: juggling kernel objects, log files or bluetooth syscalls from a
 * second thread while the shell boots hangs the console at the boot logo. QuickMenuReborn uses a 4
 * second delay for the same reason; we stay a little above that.
 */
#define KMOD_EVENT_BOOT_DELAY_US (5 * 1000 * 1000)

/** Idle polling interval once awake. */
#define KMOD_EVENT_POLL_INTERVAL_US (200 * 1000)

typedef void (*KmeCallback)(void);
typedef void (*KmeCallbackEvent)(const VqmbtEvent* event);

/**
 * Start the polling thread.
 *
 * @param on_start Called once the boot delay elapsed (may be NULL).
 * @param on_event_dropped Called when kernel events were dropped (may be NULL).
 * @param on_event Called per bluetooth event (may be NULL).
 * @param on_poll Called once per idle cycle (may be NULL).
 */
void kmod_event_start(KmeCallback on_start, KmeCallback on_event_dropped, KmeCallbackEvent on_event, KmeCallback on_poll);
void kmod_event_stop(void);

#endif  // KMOD_EVENT_H
