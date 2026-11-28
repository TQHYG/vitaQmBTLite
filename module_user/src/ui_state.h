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
 * @brief Turning a bluetooth snapshot into what the Quick Menu block shows.
 *
 * Deliberately free of ScePaf and SCE dependencies so it can be unit tested on the host. The C++
 * layer only has to move the produced strings into PAF widgets.
 ******************************************************************************/

#ifndef UI_STATE_H
#define UI_STATE_H

#include <stdbool.h>
#include <wchar.h>

#include "i18n.h"

/** Longest device name (in characters) shown before it gets an ellipsis. */
#define UI_NAME_MAX_CHARS 24

/** What the background queue is doing, mirrored from VqmbtQueueMode/State. */
typedef enum UiQueueKind : int {
    UI_QUEUE_NONE = 0,    // nothing running
    UI_QUEUE_CONNECT,     // connecting every paired device
    UI_QUEUE_DISCONNECT,  // disconnecting every connected device
} UiQueueKind;

/** Everything the block needs to know about the bluetooth subsystem. */
typedef struct UiSnapshot {
    bool bluetooth_on;
    int paired_count;                  // registered (paired) devices
    int connected_count;               // currently connected devices
    const char* first_connected_name;  // UTF-8 name of one connected device, NULL if none
    UiQueueKind queue_kind;
} UiSnapshot;

/** What the block should display, and which actions are available. */
typedef struct UiViewModel {
    I18nStringId status_text;  // Template for the status line.
    const char* name;          // UTF-8 argument for the %s in status_text, or NULL.
    int number;                // Argument for the %d in status_text.
    bool connect_enabled;      // False while bluetooth is off, busy, or nothing to connect.
    bool disconnect_enabled;   // False while bluetooth is off, busy, or nothing connected.
    bool busy;                 // True while the queue runs.
} UiViewModel;

/**
 * Decide what to show for a snapshot.
 *
 * @param snapshot Current state.
 * @param view_model Receives the display model.
 */
void ui_compute(const UiSnapshot* snapshot, UiViewModel* view_model);

/**
 * Render the status line.
 *
 * @param view_model Model produced by ui_compute().
 * @param lang_index System language index.
 * @param buffer Output buffer.
 * @param capacity Output capacity in wchar_t.
 * @return Number of characters written (excluding the terminator), or -1 on error.
 */
int ui_render_status(const UiViewModel* view_model, int lang_index, wchar_t* buffer, int capacity);

/**
 * Convert UTF-8 to wchar_t, abbreviating names longer than UI_NAME_MAX_CHARS.
 *
 * @param utf8 Source string (may be NULL).
 * @param max_chars Maximum characters to emit before the ellipsis, or -1 for no limit.
 * @param buffer Output buffer.
 * @param capacity Output capacity in wchar_t.
 * @return Number of characters written (excluding the terminator), or -1 on error.
 */
int ui_utf8_to_wchar(const char* utf8, int max_chars, wchar_t* buffer, int capacity);

#endif  // UI_STATE_H
