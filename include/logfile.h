/*
This file is part of vitaQmBluetooth.
Copyright © 2026 Robpol86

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
 * @brief Module-agnostic macros for log files.
 ******************************************************************************/

#ifndef LOGFILE_H
#define LOGFILE_H

// Single log file, no directories. Only written by diagnostic (debug) builds.
#define LOGFILE_PATH "ux0:data/" PROJECT_NAME ".log"

#define LOGFILE_LINE_BUFFER 512

#ifndef NDEBUG
#define LOG_MESSAGE_TO_FILE(fmt, ...) logfile_write_line(fmt, ##__VA_ARGS__)
#else
#define LOG_MESSAGE_TO_FILE(fmt, ...) ((void)0)
#endif  // NDEBUG

#endif  // LOGFILE_H
