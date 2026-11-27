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
 * @brief UI strings for the Quick Menu row.
 ******************************************************************************/

#ifndef I18N_H
#define I18N_H

#include <wchar.h>

/** Strings the row needs. Keep the order stable: tables are indexed by it. */
typedef enum I18nStringId : int {
    I18N_TITLE = 0,              // Section title, e.g. "Bluetooth Devices".
    I18N_STATUS_BT_OFF,          // Bluetooth subsystem disabled.
    I18N_STATUS_DISCONNECTED,    // Nothing connected, nothing paired.
    I18N_STATUS_PAIRED_ONLY,     // Nothing connected, N devices paired: "%d".
    I18N_STATUS_CONNECTED,       // One connected device: "%s".
    I18N_STATUS_CONNECTED_MORE,  // Two or more connected: "%s" plus "%d".
    I18N_STATUS_CONNECTING,      // Queue running: "%d/%d".
    I18N_BUTTON_CONNECT,         // Right-hand button, idle.
    I18N_BUTTON_CONNECTING,      // Right-hand button, queue running.
    I18N_STRING_COUNT,
} I18nStringId;

/** System language indices reported by sceRegMgrUtilityGetInt(0x37502, ...). */
typedef enum I18nLanguageIndex : int {
    I18N_SYS_LANG_JA = 0,
    I18N_SYS_LANG_EN = 1,
    I18N_SYS_LANG_FR = 2,
    I18N_SYS_LANG_ES = 3,
    I18N_SYS_LANG_DE = 4,
    I18N_SYS_LANG_IT = 5,
    I18N_SYS_LANG_NL = 6,
    I18N_SYS_LANG_PT = 7,
    I18N_SYS_LANG_RU = 8,
    I18N_SYS_LANG_KO = 9,
    I18N_SYS_LANG_ZH_HANT = 10,
    I18N_SYS_LANG_ZH_HANS = 11,
    I18N_SYS_LANG_FI = 12,
    I18N_SYS_LANG_SV = 13,
    I18N_SYS_LANG_DA = 14,
    I18N_SYS_LANG_NB = 15,
    I18N_SYS_LANG_PL = 16,
    I18N_SYS_LANG_PT_BR = 17,
    I18N_SYS_LANG_EN_GB = 18,
    I18N_SYS_LANG_TR = 19,
    I18N_SYS_LANG_COUNT = 20,
} I18nLanguageIndex;

/**
 * Look up a translated string.
 *
 * Languages without a translation fall back to English.
 *
 * @param lang_index System language index (0..19).
 * @param id String to fetch.
 * @return NUL terminated string, never NULL.
 */
const wchar_t* i18n_lookup(int lang_index, I18nStringId id);

/**
 * Read the system language and cache it for i18n_current().
 */
void i18n_init(void);

/**
 * Fetch a string in the language cached by i18n_init().
 *
 * @param id String to fetch.
 * @return NUL terminated string, never NULL.
 */
const wchar_t* i18n_current(I18nStringId id);

/**
 * Current system language index (I18N_SYS_LANG_EN unless i18n_init() ran).
 *
 * @return System language index.
 */
int i18n_current_index(void);

#endif  // I18N_H
