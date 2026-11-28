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
 ******************************************************************************/

#include "ui_state.h"

#include <limits.h>
#include <stddef.h>

/** Appended to device names that had to be abbreviated. */
#define ELLIPSIS_CHAR 0x2026

/**
 * Decode one UTF-8 sequence.
 *
 * Every continuation read is guarded against the terminator, so invalid input degrades to '?' instead
 * of reading past the string.
 *
 * @param src Source bytes.
 * @param out_cp Receives the code point.
 * @return Number of bytes consumed (never 0).
 */
static int utf8_next(const char* src, unsigned int* out_cp) {
    const unsigned char* s = (const unsigned char*)src;

    if (s[0] < 0x80) {
        *out_cp = s[0];
        return 1;
    }
    if ((s[0] & 0xE0) == 0xC0 && s[1] != 0 && (s[1] & 0xC0) == 0x80) {
        *out_cp = ((unsigned int)(s[0] & 0x1F) << 6) | (s[1] & 0x3F);
        return 2;
    }
    if ((s[0] & 0xF0) == 0xE0 && s[1] != 0 && (s[1] & 0xC0) == 0x80 && s[2] != 0 && (s[2] & 0xC0) == 0x80) {
        *out_cp = ((unsigned int)(s[0] & 0x0F) << 12) | ((unsigned int)(s[1] & 0x3F) << 6) | (s[2] & 0x3F);
        return 3;
    }
    if ((s[0] & 0xF8) == 0xF0 && s[1] != 0 && (s[1] & 0xC0) == 0x80 && s[2] != 0 && (s[2] & 0xC0) == 0x80 && s[3] != 0 &&
        (s[3] & 0xC0) == 0x80) {
        *out_cp = ((unsigned int)(s[0] & 0x07) << 18) | ((unsigned int)(s[1] & 0x3F) << 12) |
                  ((unsigned int)(s[2] & 0x3F) << 6) | (s[3] & 0x3F);
        return 4;
    }

    *out_cp = '?';
    return 1;
}

int ui_utf8_to_wchar(const char* utf8, int max_chars, wchar_t* buffer, int capacity) {
    if (buffer == NULL || capacity <= 0) {
        return -1;
    }
    buffer[0] = L'\0';
    if (utf8 == NULL) {
        return 0;
    }

    int written = 0;
    int chars = 0;
    const char* cursor = utf8;
    while (*cursor != '\0') {
        unsigned int code_point = 0;
        const int size = utf8_next(cursor, &code_point);
        cursor += size;

        if (max_chars >= 0 && chars >= max_chars) {
            if (written + 1 < capacity) {
                buffer[written++] = (wchar_t)ELLIPSIS_CHAR;
            }
            break;
        }
        if (written + 1 >= capacity) {
            break;
        }
#if WCHAR_MAX < 0x10000
        if (code_point > 0xFFFF) {
            code_point = '?';  // 16-bit wchar_t cannot represent characters outside the BMP.
        }
#endif
        buffer[written++] = (wchar_t)code_point;
        chars++;
    }
    buffer[written] = L'\0';

    return written;
}

void ui_compute(const UiSnapshot* snapshot, UiViewModel* view_model) {
    if (snapshot == NULL || view_model == NULL) {
        return;
    }

    // Defaults: nothing connected, nothing to do.
    view_model->status_text = I18N_STATUS_DISCONNECTED;
    view_model->name = NULL;
    view_model->number = 0;
    view_model->connect_enabled = false;
    view_model->disconnect_enabled = false;
    view_model->busy = false;

    if (!snapshot->bluetooth_on) {
        view_model->status_text = I18N_STATUS_BT_OFF;
        return;
    }

    if (snapshot->queue_kind != UI_QUEUE_NONE) {
        view_model->status_text =
            snapshot->queue_kind == UI_QUEUE_CONNECT ? I18N_STATUS_CONNECTING : I18N_STATUS_DISCONNECTING;
        view_model->busy = true;
        return;
    }

    if (snapshot->connected_count > 0) {
        view_model->name = snapshot->first_connected_name;
        if (snapshot->connected_count > 1) {
            view_model->status_text = I18N_STATUS_CONNECTED_MORE;
            view_model->number = snapshot->connected_count - 1;
        } else {
            view_model->status_text = I18N_STATUS_CONNECTED;
        }
        view_model->disconnect_enabled = true;
        view_model->connect_enabled = snapshot->paired_count > snapshot->connected_count;
        return;
    }

    // Nothing connected: only "connect all" makes sense, and only if something is paired.
    view_model->connect_enabled = snapshot->paired_count > 0;
}

/**
 * Append one character.
 *
 * @param buffer Output buffer.
 * @param capacity Capacity in wchar_t.
 * @param written Characters written so far.
 * @param character Character to append.
 * @return Updated character count, or -1 when there is no room left.
 */
static int append_char(wchar_t* buffer, int capacity, int written, wchar_t character) {
    if (written + 1 >= capacity) {
        return -1;
    }
    buffer[written] = character;
    return written + 1;
}

/**
 * Append a NUL terminated wide string.
 *
 * @param buffer Output buffer.
 * @param capacity Capacity in wchar_t.
 * @param written Characters written so far.
 * @param text Text to append.
 * @return Updated character count, or -1 when there is no room left.
 */
static int append_wide(wchar_t* buffer, int capacity, int written, const wchar_t* text) {
    int count = written;
    for (const wchar_t* cursor = text; *cursor != L'\0'; cursor++) {
        count = append_char(buffer, capacity, count, *cursor);
        if (count < 0) {
            return -1;
        }
    }
    return count;
}

/**
 * Append a decimal number.
 *
 * @param buffer Output buffer.
 * @param capacity Capacity in wchar_t.
 * @param written Characters written so far.
 * @param value Value to append.
 * @return Updated character count, or -1 when there is no room left.
 */
static int append_number(wchar_t* buffer, int capacity, int written, int value) {
    wchar_t digits[16];
    int count = 0;
    unsigned int magnitude = value < 0 ? (unsigned int)(-value) : (unsigned int)value;

    do {
        digits[count++] = (wchar_t)(L'0' + (magnitude % 10U));
        magnitude /= 10U;
    } while (magnitude != 0U && count < (int)(sizeof(digits) / sizeof(digits[0])));

    int out = written;
    if (value < 0) {
        out = append_char(buffer, capacity, out, L'-');
        if (out < 0) {
            return -1;
        }
    }
    while (count > 0) {
        out = append_char(buffer, capacity, out, digits[--count]);
        if (out < 0) {
            return -1;
        }
    }

    return out;
}

/**
 * Append a device name, abbreviated to UI_NAME_MAX_CHARS.
 *
 * @param buffer Output buffer.
 * @param capacity Capacity in wchar_t.
 * @param written Characters written so far.
 * @param name UTF-8 device name (may be NULL).
 * @return Updated character count, or -1 when there is no room left.
 */
static int append_name(wchar_t* buffer, int capacity, int written, const char* name) {
    wchar_t name_buffer[UI_NAME_MAX_CHARS + 2];
    ui_utf8_to_wchar(name != NULL ? name : "", UI_NAME_MAX_CHARS, name_buffer,
                     (int)(sizeof(name_buffer) / sizeof(name_buffer[0])));
    return append_wide(buffer, capacity, written, name_buffer);
}

int ui_render_status(const UiViewModel* view_model, int lang_index, wchar_t* buffer, int capacity) {
    if (view_model == NULL || buffer == NULL || capacity <= 0) {
        return -1;
    }

    const wchar_t* template_wide = i18n_lookup(lang_index, view_model->status_text);
    int written = 0;
    for (const wchar_t* cursor = template_wide; *cursor != L'\0'; cursor++) {
        if (*cursor != L'%') {
            written = append_char(buffer, capacity, written, *cursor);
        } else {
            cursor++;
            switch (*cursor) {
                case L's':
                    written = append_name(buffer, capacity, written, view_model->name);
                    break;
                case L'd':
                    written = append_number(buffer, capacity, written, view_model->number);
                    break;
                case L'%':
                    written = append_char(buffer, capacity, written, L'%');
                    break;
                case L'\0':
                    cursor--;  // Trailing '%': end the loop naturally.
                    break;
                default:
                    written = append_char(buffer, capacity, written, L'%');
                    if (written >= 0) {
                        written = append_char(buffer, capacity, written, *cursor);
                    }
                    break;
            }
        }

        if (written < 0) {
            // Buffer full: truncate the rest instead of failing, the row must still show something.
            written = capacity - 1;
            break;
        }
    }

    buffer[written] = L'\0';
    return written;
}
