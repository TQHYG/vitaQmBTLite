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
 * @brief Module-specific functions for log files.
 *
 * Diagnostic builds append to a single file (ux0:data/<PROJECT_NAME>.log).
 * Release builds compile all of this out (NDEBUG).
 ******************************************************************************/

#include "logfile.h"

#include <psp2kern/io/fcntl.h>
#include <psp2kern/kernel/sysclib.h>
#include <stdbool.h>

#include "log.h"

#ifndef NDEBUG
static bool is_initialized = false;
#endif  // NDEBUG

/**
 * Initialize the log file dependencies.
 *
 * The log file lives directly in the ux0:data root, which always exists, so there is nothing to create up front.
 */
void logfile_init(void) {
#ifndef NDEBUG
    is_initialized = true;
#endif  // NDEBUG
}

/**
 * Write a log statement to the log file.
 *
 * TODO: Optimize (keeping the file open would cut one open/close pair per line).
 *
 * @param line Log statement format string (supports %s and other format specifiers).
 * @param ... Arguments for the format specifiers.
 */
void logfile_write_line(const char* line, ...) {
#ifndef NDEBUG
    if (!is_initialized) {
        return;
    }
    int ret = 0;

    // Format line.
    char buffer[LOGFILE_LINE_BUFFER];
    va_list args;
    va_start(args, line);
    ret = vsnprintf(buffer, sizeof(buffer), line, args);
    va_end(args);  // NOLINT(clang-analyzer-security.VAList)
    if (ret < 0) {
        LOG_ERROR("vsnprintf returned error 0x%08X", ret);
        return;
    }
    int buffer_len = ret;
    if ((size_t)buffer_len >= sizeof(buffer)) {
        // Truncated
        static const char marker[] = " Truncated\n";
        const size_t marker_len = sizeof(marker) - 1;  // exclude NUL
        buffer_len = sizeof(buffer) - 1;
        memcpy(&buffer[buffer_len - marker_len], marker, marker_len);
    }

    // Write to log file.
    SceUID fd = ksceIoOpen(LOGFILE_PATH, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0666);
    if (fd < 0) {
        is_initialized = false;
        LOG_ERROR("ksceIoOpen(log_file_path=\"%s\") returned error 0x%08X", LOGFILE_PATH, fd);
        return;
    }
    ksceIoWrite(fd, buffer, buffer_len);
    ksceIoClose(fd);
#else
    (void)line;
#endif  // NDEBUG
}
