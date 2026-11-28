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
 * @brief UI strings for the Quick Menu block.
 *
 * Four languages are translated (English, Japanese, Simplified and Traditional Chinese); every other
 * system language falls back to English.
 ******************************************************************************/

#include "i18n.h"

#include <stddef.h>

#ifdef VQMBT_TARGET_VITA
#include <psp2/registrymgr.h>
#endif  // VQMBT_TARGET_VITA

/** Registry key holding the system language index. */
#define REGMGR_SYSTEM_LANGUAGE 0x37502

static const wchar_t* const STRINGS_EN[I18N_STRING_COUNT] = {
    [I18N_TITLE] = L"Bluetooth devices",
    [I18N_STATUS_BT_OFF] = L"Bluetooth is off",
    [I18N_STATUS_DISCONNECTED] = L"Not connected",
    [I18N_STATUS_CONNECTED] = L"Connected: %s",
    [I18N_STATUS_CONNECTED_MORE] = L"Connected: %s (+%d)",
    [I18N_STATUS_CONNECTING] = L"Connecting\u2026",
    [I18N_STATUS_DISCONNECTING] = L"Disconnecting\u2026",
    [I18N_BUTTON_CONNECT_ALL] = L"Connect all",
    [I18N_BUTTON_DISCONNECT_ALL] = L"Disconnect all",
};

static const wchar_t* const STRINGS_JA[I18N_STRING_COUNT] = {
    [I18N_TITLE] = L"Bluetooth \u30c7\u30d0\u30a4\u30b9",
    [I18N_STATUS_BT_OFF] = L"Bluetooth \u306f\u30aa\u30d5\u3067\u3059",
    [I18N_STATUS_DISCONNECTED] = L"\u672a\u63a5\u7d9a",
    [I18N_STATUS_CONNECTED] = L"\u63a5\u7d9a\u4e2d\uff1a%s",
    [I18N_STATUS_CONNECTED_MORE] = L"\u63a5\u7d9a\u4e2d\uff1a%s (+%d)",
    [I18N_STATUS_CONNECTING] = L"\u63a5\u7d9a\u3057\u3066\u3044\u307e\u3059\u2026",
    [I18N_STATUS_DISCONNECTING] = L"\u5207\u65ad\u3057\u3066\u3044\u307e\u3059\u2026",
    [I18N_BUTTON_CONNECT_ALL] = L"\u3059\u3079\u3066\u63a5\u7d9a",
    [I18N_BUTTON_DISCONNECT_ALL] = L"\u3059\u3079\u3066\u5207\u65ad",
};

static const wchar_t* const STRINGS_ZH_HANS[I18N_STRING_COUNT] = {
    [I18N_TITLE] = L"\u84dd\u7259\u8bbe\u5907",
    [I18N_STATUS_BT_OFF] = L"\u84dd\u7259\u5df2\u5173\u95ed",
    [I18N_STATUS_DISCONNECTED] = L"\u672a\u8fde\u63a5",
    [I18N_STATUS_CONNECTED] = L"\u5df2\u8fde\u63a5%s",
    [I18N_STATUS_CONNECTED_MORE] = L"\u5df2\u8fde\u63a5%s (+%d)",
    [I18N_STATUS_CONNECTING] = L"\u6b63\u5728\u8fde\u63a5\u2026",
    [I18N_STATUS_DISCONNECTING] = L"\u6b63\u5728\u65ad\u5f00\u2026",
    [I18N_BUTTON_CONNECT_ALL] = L"\u8fde\u63a5\u5168\u90e8",
    [I18N_BUTTON_DISCONNECT_ALL] = L"\u65ad\u5f00\u5168\u90e8",
};

static const wchar_t* const STRINGS_ZH_HANT[I18N_STRING_COUNT] = {
    [I18N_TITLE] = L"\u85cd\u7259\u88dd\u7f6e",
    [I18N_STATUS_BT_OFF] = L"\u85cd\u7259\u5df2\u95dc\u9589",
    [I18N_STATUS_DISCONNECTED] = L"\u672a\u9023\u7dda",
    [I18N_STATUS_CONNECTED] = L"\u5df2\u9023\u7dda%s",
    [I18N_STATUS_CONNECTED_MORE] = L"\u5df2\u9023\u7dda%s (+%d)",
    [I18N_STATUS_CONNECTING] = L"\u6b63\u5728\u9023\u7dda\u2026",
    [I18N_STATUS_DISCONNECTING] = L"\u6b63\u5728\u65b7\u958b\u2026",
    [I18N_BUTTON_CONNECT_ALL] = L"\u9023\u7dda\u5168\u90e8",
    [I18N_BUTTON_DISCONNECT_ALL] = L"\u65b7\u958b\u5168\u90e8",
};

/** Cached system language index. Defaults to English. */
static int current_lang = I18N_SYS_LANG_EN;

const wchar_t* i18n_lookup(int lang_index, I18nStringId id) {
    if (id < 0 || id >= I18N_STRING_COUNT) {
        return L"";
    }

    const wchar_t* const* table = STRINGS_EN;
    switch (lang_index) {
        case I18N_SYS_LANG_JA:
            table = STRINGS_JA;
            break;
        case I18N_SYS_LANG_ZH_HANS:
            table = STRINGS_ZH_HANS;
            break;
        case I18N_SYS_LANG_ZH_HANT:
            table = STRINGS_ZH_HANT;
            break;
        default:
            table = STRINGS_EN;
            break;
    }

    const wchar_t* str = table[id];
    if (str == NULL) {
        str = STRINGS_EN[id];
    }
    return str != NULL ? str : L"";
}

void i18n_init(void) {
#ifdef VQMBT_TARGET_VITA
    int lang = I18N_SYS_LANG_EN;
    // sceRegMgrUtilityGetInt() in older headers; VitaSDK names the same export this way.
    if (sceRegMgrSystemParamGetInt(REGMGR_SYSTEM_LANGUAGE, &lang) < 0 || lang < 0 || lang >= I18N_SYS_LANG_COUNT) {
        lang = I18N_SYS_LANG_EN;
    }
    current_lang = lang;
#else
    current_lang = I18N_SYS_LANG_EN;
#endif  // VQMBT_TARGET_VITA
}

const wchar_t* i18n_current(I18nStringId id) { return i18n_lookup(current_lang, id); }

int i18n_current_index(void) { return current_lang; }
