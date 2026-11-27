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
 * @brief The bluetooth row injected into the PS Vita Quick Menu.
 ******************************************************************************/

#ifndef QUICKMENU_ROW_H
#define QUICKMENU_ROW_H

/**
 * One worker-thread iteration. Runs on the polling thread: cheap syscalls and atomics only, never
 * PAF, never logging. Drives the worker phase machine and refreshes the "overlay is up" flag.
 */
void quickmenu_row_worker_tick(void);

/**
 * Whether the frame callback is registered yet (i.e. the shell is up and we are live).
 *
 * @return 1 when registered, 0 otherwise.
 */
int quickmenu_row_worker_ready(void);

/**
 * Unregister the per-frame callback. Called on shutdown only.
 */
void quickmenu_row_stop(void);

#endif  // QUICKMENU_ROW_H
