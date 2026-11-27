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
 * @brief Kernel-internal bluetooth helpers (not exported to user space).
 ******************************************************************************/

#ifndef BLUETOOTH_H
#define BLUETOOTH_H

#include "vqmbt.h"

int kvqmbt_internal_scan(VqmbtDeviceInfo* info, int capacity);

#endif  // BLUETOOTH_H
