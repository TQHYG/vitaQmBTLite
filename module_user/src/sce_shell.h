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
 * @brief Read-only SceShell inspection.
 *
 * Nothing here patches SceShell. The Quick Menu is reached through PAF instead (see
 * quickmenu_row.cpp), exactly like QuickMenuReborn does, because hooking SceShell proved to be a
 * boot hazard while PAF polling is the mechanism QuickMenuReborn has been shipping for years.
 *
 * This file only resolves SceShell, decodes the quick_menu_init call sites and logs them, so a wrong
 * firmware offset shows up in the log instead of in a hang.
 ******************************************************************************/

#ifndef SCE_SHELL_H
#define SCE_SHELL_H

/**
 * Resolve SceShell and log the quick_menu_init diagnostics (module NID, bl instruction, decoded
 * target, prologue dump and every call target inside the first 0x1200 bytes).
 *
 * @return 0 on success, negative on error.
 */
int sce_shell_inspect(void);

#endif  // SCE_SHELL_H
