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
 * @brief Device selection decisions for the "connect every paired device" queue.
 ******************************************************************************/

#include "cq_logic.h"

#include <psp2kern/bt.h>
#include <sce_const.h>

CqVerdict cq_verdict(int state) {
    // Only devices that are fully disconnected are worth an attempt: everything else is either
    // already connected or in the middle of a transition this queue must not disturb.
    return state == VQMBT_SCE_BT_STATE_DISCONNECTED ? CQ_VERDICT_TRY : CQ_VERDICT_SKIP_LINKED;
}

CqStartResult cq_classify_start(int ret) {
    if (ret >= 0) {
        return CQ_START_QUEUED;
    }

    switch (ret) {
        case SCE_BT_ERROR_CONNECT_START_NOT_CONNECTABLE:
            return CQ_START_SKIP_NOT_CONNECTABLE;
        case SCE_BT_ERROR_CONNECT_START_BUSY:
            return CQ_START_RETRY_BUSY;
        default:
            return CQ_START_FAILED;
    }
}

bool cq_can_retry_busy(int retries) { return retries < CQ_BUSY_RETRIES; }
