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

#include <stdbool.h>

/**
 * Called from the SceShell hook whenever the Quick Menu has been (re)built.
 *
 * Creates the row if needed, positions it between the quick setting tiles and the brightness
 * slidebar, and refreshes its labels. Must run on the shell main thread.
 *
 * @param parent_widget Root widget handed to us by quick_menu_init (an ancestor of the Quick Menu box).
 */
void quickmenu_row_on_quick_menu_ready(void* parent_widget);

/**
 * Re-read the bluetooth state and update the row labels.
 *
 * Safe to call from any thread: the PAF work is bounced to the main thread.
 */
void quickmenu_row_request_refresh(void);

#endif  // QUICKMENU_ROW_H
