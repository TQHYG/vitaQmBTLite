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
 * Ask the shell main thread to bring the row in line with the current Quick Menu.
 *
 * Any thread may call this; the PAF work is bounced to the main thread.
 */
void quickmenu_row_request_poll(void);

#endif  // QUICKMENU_ROW_H
