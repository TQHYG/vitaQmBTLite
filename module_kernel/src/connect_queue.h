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
 * @brief Serial "connect every paired device" queue.
 *
 * ksceBtStartConnect() is asynchronous and the protocol stack only accepts one host-initiated
 * connection at a time, so the devices must be walked one by one: start a connection, wait for the
 * matching SceBtEvent, then move on. Firing them in a loop returns SCE_BT_ERROR_CONNECT_START_BUSY.
 *
 * The walk runs on its own kernel thread so it keeps going after the Quick Menu (and the user
 * plugin's UI) is gone -- including while a game is in the foreground.
 ******************************************************************************/

#ifndef CONNECT_QUEUE_H
#define CONNECT_QUEUE_H

#include <psp2kern/bt.h>

#include "vqmbt.h"

int cq_start(void);
int cq_stop(void);

/**
 * Feed one bluetooth event into the queue (called from the bt_event callback thread).
 *
 * Only the currently attempted device is considered; everything else is ignored. Must not block.
 *
 * @param event Event read by bt_event.c.
 */
void cq_on_bt_event(const SceBtEvent* event);

/**
 * Abort a running queue (bluetooth turned off, or the user cancelled).
 */
void cq_abort(void);

#endif  // CONNECT_QUEUE_H
