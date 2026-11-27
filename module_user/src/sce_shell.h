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
 * Hook SceShell so that quickmenu_row_on_quick_menu_ready() runs whenever the Quick Menu is built.
 *
 * @return 0 on success, negative on error.
 */
int sce_shell_start(void);

/**
 * Release the hooks taken by sce_shell_start().
 *
 * @return 0 on success, negative on error.
 */
int sce_shell_stop(void);

#endif  // SCE_SHELL_H
