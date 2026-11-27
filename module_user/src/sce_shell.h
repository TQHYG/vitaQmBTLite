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
 * @brief SceShell hooks used to reach the Quick Menu widget tree.
 ******************************************************************************/

#ifndef SCE_SHELL_H
#define SCE_SHELL_H

/**
 * Resolve SceShell, verify the quick_menu_init call site, log diagnostics and (from stage 2 on)
 * install the hook.
 *
 * @return 0 on success, negative on error.
 */
int sce_shell_start(void);

/**
 * Check whether the hook observed a Quick Menu build since the last call.
 *
 * @param parent_out Receives the widget handed to the hooked function (may be NULL).
 * @return 1 when there is a pending notification, 0 otherwise.
 */
int sce_shell_take_hook_notification(void** parent_out);

/**
 * Release the hooks taken by sce_shell_start().
 *
 * @return 0 on success, negative on error.
 */
int sce_shell_stop(void);

#endif  // SCE_SHELL_H
