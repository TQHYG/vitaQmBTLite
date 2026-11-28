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
 * @brief Unit tests for ui_state.c.
 ******************************************************************************/

#include <cmocka.h>
#include <wchar.h>

// Include source code to test.
#include "i18n.c"      // IWYU pragma: keep
#include "ui_state.c"  // IWYU pragma: keep

#define BUFFER_CHARS 128

/**
 * Bluetooth disabled: fixed text, both actions locked.
 */
static void test_bluetooth_off(void** state) {
    (void)state;

    UiSnapshot snapshot = {.bluetooth_on = false, .paired_count = 2, .connected_count = 1};
    UiViewModel view_model = {0};
    ui_compute(&snapshot, &view_model);

    assert_int_equal(view_model.status_text, I18N_STATUS_BT_OFF);
    assert_false(view_model.connect_enabled);
    assert_false(view_model.disconnect_enabled);
    assert_false(view_model.busy);

    wchar_t buffer[BUFFER_CHARS];
    assert_true(ui_render_status(&view_model, I18N_SYS_LANG_EN, buffer, BUFFER_CHARS) >= 0);
    assert_true(wcscmp(buffer, L"Bluetooth is off") == 0);
}

/**
 * Nothing paired: nothing to connect, nothing to disconnect.
 */
static void test_nothing_paired(void** state) {
    (void)state;

    UiSnapshot snapshot = {.bluetooth_on = true, .paired_count = 0, .connected_count = 0};
    UiViewModel view_model = {0};
    ui_compute(&snapshot, &view_model);

    assert_int_equal(view_model.status_text, I18N_STATUS_DISCONNECTED);
    assert_false(view_model.connect_enabled);
    assert_false(view_model.disconnect_enabled);
}

/**
 * Paired but not connected: only "connect all" is offered.
 */
static void test_paired_only(void** state) {
    (void)state;

    UiSnapshot snapshot = {.bluetooth_on = true, .paired_count = 3, .connected_count = 0};
    UiViewModel view_model = {0};
    ui_compute(&snapshot, &view_model);

    assert_int_equal(view_model.status_text, I18N_STATUS_DISCONNECTED);
    assert_true(view_model.connect_enabled);
    assert_false(view_model.disconnect_enabled);

    wchar_t buffer[BUFFER_CHARS];
    assert_true(ui_render_status(&view_model, I18N_SYS_LANG_EN, buffer, BUFFER_CHARS) >= 0);
    assert_true(wcscmp(buffer, L"Not connected") == 0);
}

/**
 * One connected device: its name, and both actions available when something is left to connect.
 */
static void test_connected_one(void** state) {
    (void)state;

    UiSnapshot snapshot = {.bluetooth_on = true,
                           .paired_count = 2,
                           .connected_count = 1,
                           .first_connected_name = "AirPods Pro",
                           .queue_kind = UI_QUEUE_NONE};
    UiViewModel view_model = {0};
    ui_compute(&snapshot, &view_model);

    assert_int_equal(view_model.status_text, I18N_STATUS_CONNECTED);
    assert_true(view_model.disconnect_enabled);
    assert_true(view_model.connect_enabled);
    assert_false(view_model.busy);

    wchar_t buffer[BUFFER_CHARS];
    assert_true(ui_render_status(&view_model, I18N_SYS_LANG_EN, buffer, BUFFER_CHARS) >= 0);
    assert_true(wcscmp(buffer, L"Connected: AirPods Pro") == 0);
}

/**
 * Several connected devices: "+N" suffix, and nothing left to connect.
 */
static void test_connected_many(void** state) {
    (void)state;

    UiSnapshot snapshot = {.bluetooth_on = true,
                           .paired_count = 3,
                           .connected_count = 3,
                           .first_connected_name = "Ovaltine",
                           .queue_kind = UI_QUEUE_NONE};
    UiViewModel view_model = {0};
    ui_compute(&snapshot, &view_model);

    assert_int_equal(view_model.status_text, I18N_STATUS_CONNECTED_MORE);
    assert_int_equal(view_model.number, 2);
    assert_true(view_model.disconnect_enabled);
    assert_false(view_model.connect_enabled);

    wchar_t buffer[BUFFER_CHARS];
    assert_true(ui_render_status(&view_model, I18N_SYS_LANG_EN, buffer, BUFFER_CHARS) >= 0);
    assert_true(wcscmp(buffer, L"Connected: Ovaltine (+2)") == 0);
}

/**
 * While a queue runs, the status says what is happening and both actions are locked.
 */
static void test_queue_running(void** state) {
    (void)state;

    UiSnapshot snapshot = {.bluetooth_on = true,
                           .paired_count = 2,
                           .connected_count = 1,
                           .first_connected_name = "AirPods Pro",
                           .queue_kind = UI_QUEUE_CONNECT};
    UiViewModel view_model = {0};
    ui_compute(&snapshot, &view_model);

    assert_int_equal(view_model.status_text, I18N_STATUS_CONNECTING);
    assert_true(view_model.busy);
    assert_false(view_model.connect_enabled);
    assert_false(view_model.disconnect_enabled);

    wchar_t buffer[BUFFER_CHARS];
    assert_true(ui_render_status(&view_model, I18N_SYS_LANG_EN, buffer, BUFFER_CHARS) >= 0);
    assert_true(wcscmp(buffer, L"Connecting\u2026") == 0);

    snapshot.queue_kind = UI_QUEUE_DISCONNECT;
    ui_compute(&snapshot, &view_model);
    assert_int_equal(view_model.status_text, I18N_STATUS_DISCONNECTING);
    assert_true(view_model.busy);
    assert_false(view_model.connect_enabled);
    assert_false(view_model.disconnect_enabled);

    assert_true(ui_render_status(&view_model, I18N_SYS_LANG_EN, buffer, BUFFER_CHARS) >= 0);
    assert_true(wcscmp(buffer, L"Disconnecting\u2026") == 0);
}

/**
 * Bluetooth off wins over everything else.
 */
static void test_off_beats_queue(void** state) {
    (void)state;

    UiSnapshot snapshot = {
        .bluetooth_on = false, .paired_count = 1, .connected_count = 0, .queue_kind = UI_QUEUE_CONNECT};
    UiViewModel view_model = {0};
    ui_compute(&snapshot, &view_model);

    assert_int_equal(view_model.status_text, I18N_STATUS_BT_OFF);
    assert_false(view_model.busy);
    assert_false(view_model.connect_enabled);
    assert_false(view_model.disconnect_enabled);
}

/**
 * Device names longer than the limit are abbreviated with an ellipsis.
 */
static void test_name_truncation(void** state) {
    (void)state;

    wchar_t buffer[BUFFER_CHARS];
    const char* long_name = "Ovaltine Super Long Bluetooth Headset Name";

    int written = ui_utf8_to_wchar(long_name, UI_NAME_MAX_CHARS, buffer, BUFFER_CHARS);
    assert_int_equal(written, UI_NAME_MAX_CHARS + 1);
    assert_int_equal(buffer[UI_NAME_MAX_CHARS], (wchar_t)0x2026);
    assert_int_equal(buffer[UI_NAME_MAX_CHARS + 1], L'\0');

    assert_int_equal(ui_utf8_to_wchar("AirPods Pro", UI_NAME_MAX_CHARS, buffer, BUFFER_CHARS), 11);
    assert_true(wcscmp(buffer, L"AirPods Pro") == 0);

    assert_int_equal(ui_utf8_to_wchar(NULL, UI_NAME_MAX_CHARS, buffer, BUFFER_CHARS), 0);
    assert_int_equal(buffer[0], L'\0');
}

/**
 * UTF-8 input (including CJK) is decoded, invalid bytes degrade to '?'.
 */
static void test_utf8_decode(void** state) {
    (void)state;

    wchar_t buffer[BUFFER_CHARS];

    // "耳机" = U+8033 U+673A
    assert_int_equal(ui_utf8_to_wchar("\xE8\x80\xB3\xE6\x9C\xBA", -1, buffer, BUFFER_CHARS), 2);
    assert_int_equal(buffer[0], (wchar_t)0x8033);
    assert_int_equal(buffer[1], (wchar_t)0x673A);
    assert_int_equal(buffer[2], L'\0');

    assert_int_equal(ui_utf8_to_wchar("\xFF", -1, buffer, BUFFER_CHARS), 1);
    assert_int_equal(buffer[0], L'?');
}

/**
 * Chinese template renders with the translated prefix.
 */
static void test_chinese_render(void** state) {
    (void)state;

    UiSnapshot snapshot = {.bluetooth_on = true,
                           .paired_count = 2,
                           .connected_count = 1,
                           .first_connected_name = "AirPods Pro",
                           .queue_kind = UI_QUEUE_NONE};
    UiViewModel view_model = {0};
    ui_compute(&snapshot, &view_model);

    wchar_t buffer[BUFFER_CHARS];
    int written = ui_render_status(&view_model, I18N_SYS_LANG_ZH_HANS, buffer, BUFFER_CHARS);
    assert_true(written >= 3 + 11);
    // "已连接" (3 code points) followed by the device name.
    assert_int_equal(buffer[0], (wchar_t)0x5DF2);
    assert_int_equal(buffer[2], (wchar_t)0x63A5);
    assert_true(wcscmp(&buffer[3], L"AirPods Pro") == 0);
}

/**
 * Small buffers truncate instead of overflowing; degenerate arguments are rejected.
 */
static void test_small_buffer(void** state) {
    (void)state;

    UiSnapshot snapshot = {.bluetooth_on = true,
                           .paired_count = 12,
                           .connected_count = 1,
                           .first_connected_name = "AirPods Pro",
                           .queue_kind = UI_QUEUE_NONE};
    UiViewModel view_model = {0};
    ui_compute(&snapshot, &view_model);

    wchar_t buffer[8];
    int written = ui_render_status(&view_model, I18N_SYS_LANG_EN, buffer, (int)(sizeof(buffer) / sizeof(buffer[0])));
    assert_true(written >= 0);
    assert_true(written <= 7);
    assert_int_equal(buffer[written], L'\0');

    assert_int_equal(ui_render_status(&view_model, I18N_SYS_LANG_EN, buffer, 0), -1);
    assert_int_equal(ui_render_status(NULL, I18N_SYS_LANG_EN, buffer, 8), -1);
}

/**
 * Entrypoint for all tests in this file.
 */
int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_bluetooth_off),   cmocka_unit_test(test_nothing_paired),
        cmocka_unit_test(test_paired_only),     cmocka_unit_test(test_connected_one),
        cmocka_unit_test(test_connected_many),  cmocka_unit_test(test_queue_running),
        cmocka_unit_test(test_off_beats_queue), cmocka_unit_test(test_name_truncation),
        cmocka_unit_test(test_utf8_decode),     cmocka_unit_test(test_chinese_render),
        cmocka_unit_test(test_small_buffer),
    };

    return cmocka_run_group_tests(tests, NULL, NULL);
}
