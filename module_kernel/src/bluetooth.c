/*
This file is part of vitaQmBTLite.
Copyright © 2026 Robpol86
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
 * @brief Syscalls to allow the user plugin to control the bluetooth subsystem.
 ******************************************************************************/

#include <psp2kern/bt.h>
#include <psp2kern/kernel/cpu.h>
#include <psp2kern/kernel/modulemgr.h>
#include <psp2kern/kernel/sysclib.h>
#include <psp2kern/kernel/sysmem.h>
#include <psp2kern/kernel/threadmgr.h>
#include <sce_const.h>
#include <stdbool.h>

#include "log.h"
#include "vqmbt.h"

static SceBtRegisteredInfo paired_devices[VQMBT_MAX_DEVICES];

/**
 * Split the 6 raw MAC bytes of a registered device into the two integers the bluetooth API uses.
 *
 * @param sce_dev Kernel-side registration record.
 * @param mac0 Receives the first four bytes (little endian).
 * @param mac1 Receives the last two bytes (little endian).
 */
static void split_mac(const SceBtRegisteredInfo* sce_dev, unsigned int* mac0, unsigned int* mac1) {
    const unsigned char* mac = (const unsigned char*)&sce_dev->mac;
    *mac0 = ((unsigned int)mac[3] << 24) | ((unsigned int)mac[2] << 16) | ((unsigned int)mac[1] << 8) | mac[0];
    *mac1 = ((unsigned int)mac[5] << 8) | mac[4];
}

/**
 * Snapshot of every paired device, filled in kernel space.
 *
 * Shared by the syscalls below and by connect_queue.c, which needs the same data without a
 * kernel/user copy.
 *
 * @param info Kernel-space array to fill.
 * @param capacity Capacity of the array, in records.
 * @return Number of records written on success, or a negative error code on failure.
 */
int kvqmbt_internal_scan(VqmbtDeviceInfo* info, int capacity) {
    // Zero the kernel-side array to prevent ghost data.
    memset(paired_devices, 0, sizeof(paired_devices));

    // Populate the file-scoped array with all currently paired devices.
    int count = ksceBtGetRegisteredInfo(0, 0, paired_devices, capacity);
    if (count < 0) {
        LOG_ERROR("ksceBtGetRegisteredInfo returned error 0x%08X", count);
        return VQMBT_ERROR_KERNEL_SIDE;
    }
    LOG_DEBUG(0, "ksceBtGetRegisteredInfo returned count=%d capacity=%d", count, capacity);

    // Fill each record.
    for (int idx = 0; idx < count; idx++) {
        const SceBtRegisteredInfo* sce_dev = &paired_devices[idx];

        memset(&info[idx], 0, sizeof(info[idx]));
        strncpy(info[idx].name, sce_dev->name, sizeof(info[idx].name) - 1);
        info[idx].name[sizeof(info[idx].name) - 1] = '\0';
        split_mac(sce_dev, &info[idx].mac0, &info[idx].mac1);
        info[idx].state = ksceBtGetConnectingInfo(info[idx].mac0, info[idx].mac1);

        LOG_DEBUG(0, "idx=%d name=\"%s\" mac0=0x%08X mac1=0x%08X state=%d", idx, info[idx].name, info[idx].mac0,
                  info[idx].mac1, info[idx].state);
    }

    return count;
}

/**
 * Return the connection state of the device.
 *
 * @param mac0 First four bytes of the bluetooth device's MAC address.
 * @param mac1 Last two bytes of the bluetooth device's MAC address.
 * @return state ID.
 */
VqmbtInferredDevState kvqmbt_device_state(unsigned int mac0, unsigned int mac1) {
    VqmbtInferredDevState state = ksceBtGetConnectingInfo(mac0, mac1);
    LOG_DEBUG(0, "ksceBtGetConnectingInfo(mac0=%08X, mac1=%08X) returned state=%d", mac0, mac1, state);

    return state;
}

/**
 * Tell the kernel to start connecting to the bluetooth device.
 *
 * @param mac0 First four bytes of the bluetooth device's MAC address.
 * @param mac1 Last two bytes of the bluetooth device's MAC address.
 * @return 0 on success, negative on failure.
 */
int kvqmbt_connect_device(unsigned int mac0, unsigned int mac1) {
    int ret = ksceBtStartConnect(mac0, mac1);
    if (ret >= 0) {
        LOG_DEBUG(0, "ksceBtStartConnect(mac0=%08X, mac1=%08X) returned %d", mac0, mac1, ret);
        return 0;
    }

    switch (ret) {
        case SCE_BT_ERROR_CONNECT_START_NOT_CONNECTABLE:
            LOG_ERROR("ksceBtStartConnect(mac0=%08X, mac1=%08X) returned SCE_BT_ERROR_CONNECT_START_NOT_CONNECTABLE",
                      mac0, mac1);
            return VQMBT_ERROR_KERNEL_SIDE_NOT_CONNECTABLE;
        case SCE_BT_ERROR_CONNECT_START_BUSY:
            LOG_ERROR("ksceBtStartConnect(mac0=%08X, mac1=%08X) returned SCE_BT_ERROR_CONNECT_START_BUSY", mac0, mac1);
            return VQMBT_ERROR_KERNEL_SIDE_BUSY;
        default:
            LOG_ERROR("ksceBtStartConnect(mac0=%08X, mac1=%08X) returned error 0x%08X", mac0, mac1, ret);
            return ret;
    }
}

/**
 * Tell the kernel to start disconnecting the bluetooth device.
 *
 * @param mac0 First four bytes of the bluetooth device's MAC address.
 * @param mac1 Last two bytes of the bluetooth device's MAC address.
 * @return 0 on success, negative on failure.
 */
int kvqmbt_disconnect_device(unsigned int mac0, unsigned int mac1) {
    int ret = ksceBtStartDisconnect(mac0, mac1);
    if (ret >= 0) {
        LOG_DEBUG(0, "ksceBtStartDisconnect(mac0=%08X, mac1=%08X) returned %d", mac0, mac1, ret);
        return 0;
    }

    LOG_ERROR("ksceBtStartDisconnect(mac0=%08X, mac1=%08X) returned error 0x%08X", mac0, mac1, ret);
    return ret;
}

/**
 * Get all currently paired bluetooth devices.
 *
 * @param info User-space pointer to an array of VqmbtDeviceInfo records.
 * @param info_size Capacity of the user array, in records.
 * @return Number of records written on success, or a negative error code on failure.
 */
int kvqmbt_get_paired_devices(VqmbtDeviceInfo* info, int info_size) {
    // Validate.
    if (info == NULL || info_size < 1 || info_size > VQMBT_MAX_DEVICES) {
        LOG_ERROR("Invalid argument: info=%p info_size=%d", info, info_size);
        return VQMBT_ERROR_INVALID_ARGUMENT;
    }

    // Build the records in kernel space first.
    VqmbtDeviceInfo devices[VQMBT_MAX_DEVICES];
    int count = kvqmbt_internal_scan(devices, info_size);
    if (count < 0) {
        return count;
    }

    // Copy each record across the kernel/user boundary.
    for (int idx = 0; idx < count; idx++) {
        int ret = ksceKernelCopyToUser(&info[idx], &devices[idx], sizeof(devices[idx]));
        if (ret < 0) {
            LOG_ERROR("ksceKernelCopyToUser failed at index %d: 0x%08X", idx, ret);
            return VQMBT_ERROR_KERNEL_SIDE;
        }
    }

    return count;
}

/**
 * Get the bluetooth subsystem state.
 *
 * @return True if bluetooth is enabled.
 */
bool kvqmbt_bluetooth_state(void) {
    int state = ksceBtGetConfiguration();
    LOG_DEBUG(0, "ksceBtGetConfiguration returned state=0x%08X", state);

    return (bool)(state == VQMBT_SCE_BT_CONFIGURATION_ENABLED);
}
