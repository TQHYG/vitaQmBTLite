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
 * @brief Unit tests for i18n.c.
 ******************************************************************************/

#include <cmocka.h>
#include <wchar.h>

// Include source code to test.
#include "i18n.c"

/**
 * Every string is present in every table, and every language index resolves to something.
 */
static void test_all_strings_present(void** state) {
    (void)state;

    for (int lang = 0; lang < I18N_SYS_LANG_COUNT; lang++) {
        for (int id = 0; id < I18N_STRING_COUNT; id++) {
            const wchar_t* str = i18n_lookup(lang, (I18nStringId)id);
            assert_non_null(str);
            assert_true(wcslen(str) > 0);
        }
    }
}

/**
 * Only the four implemented languages differ from English.
 */
static void test_language_selection(void** state) {
    (void)state;

    assert_true(wcscmp(i18n_lookup(I18N_SYS_LANG_EN, I18N_STATUS_DISCONNECTED), L"Not connected") == 0);
    assert_true(wcscmp(i18n_lookup(I18N_SYS_LANG_FR, I18N_STATUS_DISCONNECTED), L"Not connected") == 0);
    assert_true(wcscmp(i18n_lookup(I18N_SYS_LANG_TR, I18N_STATUS_DISCONNECTED), L"Not connected") == 0);

    // Japanese / Simplified / Traditional Chinese must be translated, not fallbacks.
    assert_true(wcscmp(i18n_lookup(I18N_SYS_LANG_JA, I18N_STATUS_DISCONNECTED),
                       i18n_lookup(I18N_SYS_LANG_EN, I18N_STATUS_DISCONNECTED)) != 0);
    assert_true(wcscmp(i18n_lookup(I18N_SYS_LANG_ZH_HANS, I18N_STATUS_DISCONNECTED),
                       i18n_lookup(I18N_SYS_LANG_EN, I18N_STATUS_DISCONNECTED)) != 0);
    assert_true(wcscmp(i18n_lookup(I18N_SYS_LANG_ZH_HANT, I18N_STATUS_DISCONNECTED),
                       i18n_lookup(I18N_SYS_LANG_EN, I18N_STATUS_DISCONNECTED)) != 0);
    assert_true(wcscmp(i18n_lookup(I18N_SYS_LANG_ZH_HANS, I18N_STATUS_DISCONNECTED),
                       i18n_lookup(I18N_SYS_LANG_ZH_HANT, I18N_STATUS_DISCONNECTED)) != 0);
}

/**
 * Out of range language indices and string ids must not crash or return NULL.
 */
static void test_out_of_range(void** state) {
    (void)state;

    const int negative_lang = -1;
    const int negative_id = -1;
    const int too_large_id = I18N_STRING_COUNT;

    assert_non_null(i18n_lookup(negative_lang, I18N_TITLE));
    assert_non_null(i18n_lookup(I18N_SYS_LANG_COUNT, I18N_TITLE));
    assert_non_null(i18n_lookup(I18N_SYS_LANG_EN, (I18nStringId)negative_id));
    assert_non_null(i18n_lookup(I18N_SYS_LANG_EN, (I18nStringId)too_large_id));
}

/**
 * The cached language starts as English on the host build and can be updated.
 */
static void test_current_language(void** state) {
    (void)state;

    i18n_init();
    assert_int_equal(i18n_current_index(), I18N_SYS_LANG_EN);
    assert_true(wcscmp(i18n_current(I18N_TITLE), L"Bluetooth devices") == 0);
}

/**
 * Entrypoint for all tests in this file.
 */
int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_all_strings_present),
        cmocka_unit_test(test_language_selection),
        cmocka_unit_test(test_out_of_range),
        cmocka_unit_test(test_current_language),
    };

    return cmocka_run_group_tests(tests, NULL, NULL);
}
