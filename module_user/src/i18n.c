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
    [I18N_TITLE] = L"Bluetooth Devices",
    [I18N_STATUS_BT_OFF] = L"Bluetooth is off",
    [I18N_STATUS_DISCONNECTED] = L"Not connected",
    [I18N_STATUS_PAIRED_ONLY] = L"Not connected (%d paired)",
    [I18N_STATUS_CONNECTED] = L"Connected: %s",
    [I18N_STATUS_CONNECTED_MORE] = L"Connected: %s (+%d)",
    [I18N_STATUS_CONNECTING] = L"Connecting %d/%d",
    [I18N_BUTTON_CONNECT] = L"Connect all",
    [I18N_BUTTON_CONNECTING] = L"Connecting\u2026",
};

static const wchar_t* const STRINGS_JA[I18N_STRING_COUNT] = {
    [I18N_TITLE] = L"Bluetooth \u30c7\u30d0\u30a4\u30b9",
    [I18N_STATUS_BT_OFF] = L"Bluetooth \u306f\u30aa\u30d5\u3067\u3059",
    [I18N_STATUS_DISCONNECTED] = L"\u672a\u63a5\u7d9a",
    [I18N_STATUS_PAIRED_ONLY] = L"\u672a\u63a5\u7d9a\uff08%d \u53f0\u30da\u30a2\u30ea\u30f3\u30b0\u6e08\u307f\uff09",
    [I18N_STATUS_CONNECTED] = L"\u63a5\u7d9a\u6e08\u307f\uff1a%s",
    [I18N_STATUS_CONNECTED_MORE] = L"\u63a5\u7d9a\u6e08\u307f\uff1a%s (+%d)",
    [I18N_STATUS_CONNECTING] = L"\u63a5\u7d9a\u3057\u3066\u3044\u307e\u3059 %d/%d",
    [I18N_BUTTON_CONNECT] = L"\u3059\u3079\u3066\u63a5\u7d9a",
    [I18N_BUTTON_CONNECTING] = L"\u63a5\u7d9a\u4e2d\u2026",
};

static const wchar_t* const STRINGS_ZH_HANS[I18N_STRING_COUNT] = {
    [I18N_TITLE] = L"\u84dd\u7259\u8bbe\u5907",
    [I18N_STATUS_BT_OFF] = L"\u84dd\u7259\u5df2\u5173\u95ed",
    [I18N_STATUS_DISCONNECTED] = L"\u672a\u8fde\u63a5",
    [I18N_STATUS_PAIRED_ONLY] = L"\u672a\u8fde\u63a5\uff08%d \u53f0\u5df2\u914d\u5bf9\uff09",
    [I18N_STATUS_CONNECTED] = L"\u5df2\u8fde\u63a5\uff1a%s",
    [I18N_STATUS_CONNECTED_MORE] = L"\u5df2\u8fde\u63a5\uff1a%s (+%d)",
    [I18N_STATUS_CONNECTING] = L"\u6b63\u5728\u8fde\u63a5 %d/%d",
    [I18N_BUTTON_CONNECT] = L"\u8fde\u63a5\u6240\u6709\u8bbe\u5907",
    [I18N_BUTTON_CONNECTING] = L"\u8fde\u63a5\u4e2d\u2026",
};

static const wchar_t* const STRINGS_ZH_HANT[I18N_STRING_COUNT] = {
    [I18N_TITLE] = L"\u85cd\u7259\u88dd\u7f6e",
    [I18N_STATUS_BT_OFF] = L"\u85cd\u7259\u5df2\u95dc\u9589",
    [I18N_STATUS_DISCONNECTED] = L"\u672a\u9023\u7dda",
    [I18N_STATUS_PAIRED_ONLY] = L"\u672a\u9023\u7dda\uff08\u5df2\u914d\u5c0d %d \u53f0\uff09",
    [I18N_STATUS_CONNECTED] = L"\u5df2\u9023\u7dda\uff1a%s",
    [I18N_STATUS_CONNECTED_MORE] = L"\u5df2\u9023\u7dda\uff1a%s (+%d)",
    [I18N_STATUS_CONNECTING] = L"\u6b63\u5728\u9023\u7dda %d/%d",
    [I18N_BUTTON_CONNECT] = L"\u9023\u7dda\u6240\u6709\u88dd\u7f6e",
    [I18N_BUTTON_CONNECTING] = L"\u9023\u7dda\u4e2d\u2026",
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
