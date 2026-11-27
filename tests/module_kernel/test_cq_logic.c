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
 * @brief Unit tests for cq_logic.c.
 ******************************************************************************/

#include <cmocka.h>
#include <string.h>

// Include source code to test.
#include "cq_logic.c"

/**
 * Every device state maps to exactly one verdict.
 */
static void test_cq_verdict(void** state) {
    (void)state;

    assert_int_equal(cq_verdict(VQMBT_SCE_BT_STATE_DISCONNECTED), CQ_VERDICT_TRY);
    assert_int_equal(cq_verdict(VQMBT_SCE_BT_STATE_CONNECTED_HID), CQ_VERDICT_SKIP_LINKED);
    assert_int_equal(cq_verdict(VQMBT_SCE_BT_STATE_CONNECTED), CQ_VERDICT_SKIP_LINKED);
    assert_int_equal(cq_verdict(VQMBT_SCE_BT_STATE_CONNECTING), CQ_VERDICT_SKIP_LINKED);
    assert_int_equal(cq_verdict(VQMBT_SCE_BT_STATE_DISCONNECTING), CQ_VERDICT_SKIP_LINKED);
    assert_int_equal(cq_verdict(VQMBT_SCE_BT_STATE_REGISTERING), CQ_VERDICT_SKIP_LINKED);
    assert_int_equal(cq_verdict(VQMBT_SCE_BT_STATE_UNKNOWN0), CQ_VERDICT_SKIP_LINKED);
}

/**
 * ksceBtStartConnect() return values are classified the way the queue needs.
 */
static void test_cq_classify_start(void** state) {
    (void)state;

    assert_int_equal(cq_classify_start(0), CQ_START_QUEUED);
    assert_int_equal(cq_classify_start(1), CQ_START_QUEUED);
    assert_int_equal(cq_classify_start(SCE_BT_ERROR_CONNECT_START_NOT_CONNECTABLE), CQ_START_SKIP_NOT_CONNECTABLE);
    assert_int_equal(cq_classify_start(SCE_BT_ERROR_CONNECT_START_BUSY), CQ_START_RETRY_BUSY);
    assert_int_equal(cq_classify_start(0x80102000), CQ_START_FAILED);
}

/**
 * Busy retries are bounded so a stuck stack cannot loop forever.
 */
static void test_cq_can_retry_busy(void** state) {
    (void)state;

    assert_true(cq_can_retry_busy(0));
    assert_true(cq_can_retry_busy(CQ_BUSY_RETRIES - 1));
    assert_false(cq_can_retry_busy(CQ_BUSY_RETRIES));
    assert_false(cq_can_retry_busy(CQ_BUSY_RETRIES + 1));
}

/**
 * Entrypoint for all tests in this file.
 */
int main(void) {
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_cq_verdict),
        cmocka_unit_test(test_cq_classify_start),
        cmocka_unit_test(test_cq_can_retry_busy),
    };

    return cmocka_run_group_tests(tests, NULL, NULL);
}
