/*
This file is part of vitaQmBTLite.
Copyright 漏 2026 TQHYG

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
 * @brief SceShell hooks used to reach the Quick Menu widget tree.
 *
 * We hook one function: the `bl` target inside quick_menu_init that SceShell calls for the music
 * widget (quick_menu_init + 0x1006). The offset table and the meaning of +0x1006 come from
 * QuickMenuPlus, which ships this hook for 3.60-3.73.
 *
 * The hook itself does nothing but count invocations (and remember the widget handed to it): all
 * widget work happens later, on the shell main thread. Calling into PAF from inside the hook would
 * re-enter the shell's own initialisation path.
 *
 * VQMBT_STAGE controls how much of this is active, so a single build can be bisected on hardware:
 *   0: read-only diagnostics only (no hook, no threads, no kernel syscalls)
 *   1: + event polling thread
 *   2: + hook that only counts invocations
 *   3: + widget work on the main thread (the real plugin)
 ******************************************************************************/

#include "sce_shell.h"

#include <psp2/kernel/modulemgr.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <taihen.h>

#include "log.h"

#ifndef VQMBT_STAGE
#define VQMBT_STAGE 3
#endif

/** Offset of the `bl music_widget_init` instruction inside quick_menu_init. */
#define QMI_BL_MUSIC_WIDGET_INIT 0x1006

/** How much of quick_menu_init to scan for call targets when logging diagnostics. */
#define QMI_SCAN_BYTES 0x1200

/**
 * Continue the taiHEN hook chain.
 *
 * Equivalent to taihen.h's TAI_CONTINUE(), but keeps the hooked function's prototype. Chaining this
 * way keeps every other plugin's hook alive (QuickMenuPlus hooks the same address).
 */
#define VQMBT_TAI_NEXT(fn, href, ...)                                                                              \
    ({                                                                                                             \
        struct _tai_hook_user* cur_ = (struct _tai_hook_user*)(href);                                              \
        struct _tai_hook_user* next_ = (struct _tai_hook_user*)cur_->next;                                         \
        (next_ == NULL) ? ((__typeof__(&fn))cur_->old)(__VA_ARGS__) : ((__typeof__(&fn))next_->func)(__VA_ARGS__); \
    })

static tai_hook_ref_t hook_ref = 0;
static SceUID hook_id = -1;
#if VQMBT_STAGE >= 2
static _Atomic int hook_hits = 0;
static _Atomic uintptr_t hook_parent = 0;
static int music_widget_init_hook(int r0, void* parent);
#endif

/**
 * Look up the offset of quick_menu_init from the start of SceShell's seg0.
 *
 * @param module_nid SceShell module NID (firmware identifier).
 * @return Offset in bytes, or 0 when this firmware is unsupported.
 */
static uint32_t quick_menu_init_offset(uint32_t module_nid) {
    switch (module_nid) {
        case 0x0552F692:  // 3.60 retail
        case 0x532155E5:  // 3.61 retail
            return 0x14C408;
        case 0xBB4B0A3E:  // 3.63 retail
        case 0x5549BF1F:  // 3.65 retail (primary target)
        case 0x34B4D82E:  // 3.67 retail
        case 0x12DAC0F3:  // 3.68 retail
        case 0x0703C828:  // 3.69 retail
        case 0x2053B5A5:  // 3.70 retail
        case 0xF476E785:  // 3.71 retail
        case 0x939FFBE9:  // 3.72 retail
        case 0x734D476A:  // 3.73 retail
            return 0x14C460;
        case 0xEAB89D5C:  // 3.60 testkit
            return 0x14483C;
        case 0x587F9CED:  // 3.65 testkit
            return 0x144894;
        case 0x6CB01295:  // 3.60 devkit
            return 0x143E40;
        default:
            return 0;
    }
}

/**
 * Whether a halfword pair starts a Thumb-2 BL or BLX.
 *
 * @param hw1 First halfword (instruction low half).
 * @param hw2 Second halfword.
 * @return True for BL (T1) and BLX (T2).
 */
static bool is_bl(uint32_t hw1, uint32_t hw2) {
    if ((hw1 & 0xF800) != 0xF000) {
        return false;
    }
    const int bl = ((hw2 & 0xD000) == 0xD000);
    const int blx = ((hw2 & 0xD001) == 0xC000);
    return (bool)(bl | blx);
}

/**
 * Decode a Thumb-2 BL (T1) instruction into its absolute target address.
 *
 * @param insn_addr Address of the instruction itself.
 * @param insn Raw instruction word (little endian).
 * @return Absolute target address.
 */
static uintptr_t decode_bl_target(uintptr_t insn_addr, uint32_t insn) {
    const uint32_t h1 = insn & 0xFFFF;
    const uint32_t h2 = (insn >> 16) & 0xFFFF;

    const int32_t s = (int32_t)((h1 & 0x0400) >> 10);
    const int32_t j1 = (int32_t)((h2 & 0x2000) >> 13);
    const int32_t j2 = (int32_t)((h2 & 0x0800) >> 11);
    const int32_t i1 = (j1 ^ s) ^ 1;
    const int32_t i2 = (j2 ^ s) ^ 1;
    const uint32_t imm10 = h1 & 0x03FF;
    const uint32_t imm11 = h2 & 0x07FF;

    uint32_t offset = ((uint32_t)s << 31) | ((uint32_t)i1 << 30) | ((uint32_t)i2 << 29) | (imm10 << 19) | (imm11 << 8);
    int32_t signed_offset = (int32_t)offset;
    signed_offset >>= 7;  // Arithmetic shift, sign extends.

    // PC reads as the instruction address + 4 in Thumb.
    return insn_addr + 4 + (uintptr_t)(intptr_t)signed_offset;
}

/**
 * Log every BL/BLX call target inside the first QMI_SCAN_BYTES of quick_menu_init.
 *
 * This is what lets us identify the brightness slidebar construction site without guessing: the
 * targets are printed as seg0-relative offsets, which are stable across boots.
 *
 * @param seg0 SceShell seg0 base address.
 * @param quick_menu_init Address of quick_menu_init.
 */
static void log_call_targets(uintptr_t seg0, uintptr_t quick_menu_init) {
    LOG_INFO("quick_menu_init call targets (seg0=0x%08X):", (unsigned int)seg0);

    for (uint32_t off = 0; off < QMI_SCAN_BYTES; off += 2) {
        const uintptr_t insn_addr = quick_menu_init + off;
        const uint32_t hw1 = *(const uint16_t*)insn_addr;
        if (!is_bl(hw1, *(const uint16_t*)(insn_addr + 2))) {
            continue;
        }

        const uint32_t insn = *(const uint32_t*)insn_addr;
        const uintptr_t target = decode_bl_target(insn_addr, insn);
        LOG_INFO("  +0x%04X insn=0x%08X -> 0x%08X (seg0+0x%X)", off, insn, (unsigned int)target,
                 (unsigned int)(target - seg0));
    }
}

/**
 * Log the first bytes of a function so its prologue can be eyeballed against the .elf.
 *
 * @param name Human readable label.
 * @param addr Address to dump.
 */
static void log_prologue(const char* name, uintptr_t addr) {
    const uint32_t* words = (const uint32_t*)addr;
    LOG_INFO("%s @0x%08X: %08X %08X %08X %08X", name, (unsigned int)addr, words[0], words[1], words[2], words[3]);
}

/**
 * Hook installed on SceShell's music widget initialisation.
 *
 * Counting only: no logging (the file system may not be ready), no PAF calls.
 *
 * @param r0 First argument (widget container owned by the music widget).
 * @param parent Widget handed over by quick_menu_init (an ancestor of the Quick Menu box).
 * @return Whatever the rest of the chain returns.
 */
#if VQMBT_STAGE >= 2
static int music_widget_init_hook(int r0, void* parent) {
    int ret = VQMBT_TAI_NEXT(music_widget_init_hook, hook_ref, r0, parent);

    atomic_store(&hook_parent, (uintptr_t)parent);
    atomic_fetch_add(&hook_hits, 1);

    return ret;
}
#endif  // VQMBT_STAGE >= 2

/**
 * Resolve SceShell, verify the call site and (depending on VQMBT_STAGE) install the hook.
 *
 * @return 0 on success, negative on error.
 */
static int resolve_and_hook(void) {
    tai_module_info_t minfo;
    minfo.size = sizeof(minfo);
    int ret = taiGetModuleInfo("SceShell", &minfo);
    if (ret < 0) {
        LOG_ERROR("taiGetModuleInfo(SceShell) returned error 0x%08X", ret);
        return ret;
    }

    const uint32_t qmi_offset = quick_menu_init_offset(minfo.module_nid);
    if (qmi_offset == 0) {
        LOG_ERROR("Unsupported SceShell (module_nid=0x%08X)", minfo.module_nid);
        return -1;
    }

    SceKernelModuleInfo sce_minfo;
    sce_minfo.size = sizeof(sce_minfo);
    ret = sceKernelGetModuleInfo(minfo.modid, &sce_minfo);
    if (ret < 0) {
        LOG_ERROR("sceKernelGetModuleInfo returned error 0x%08X", ret);
        return ret;
    }

    const uintptr_t seg0 = (uintptr_t)sce_minfo.segments[0].vaddr;
    const uintptr_t seg0_end = seg0 + sce_minfo.segments[0].memsz;
    const uintptr_t quick_menu_init = seg0 + qmi_offset;
    const uintptr_t bl_addr = quick_menu_init + QMI_BL_MUSIC_WIDGET_INIT;
    const uint32_t insn = *(const uint32_t*)bl_addr;
    const uintptr_t target = decode_bl_target(bl_addr, insn);

    LOG_INFO("SceShell nid=0x%08X seg0=0x%08X size=0x%X", minfo.module_nid, (unsigned int)seg0,
             (unsigned int)sce_minfo.segments[0].memsz);
    LOG_INFO("quick_menu_init=0x%08X (seg0+0x%X)", (unsigned int)quick_menu_init, qmi_offset);
    LOG_INFO("bl @+0x%X insn=0x%08X -> 0x%08X (seg0+0x%X)", QMI_BL_MUSIC_WIDGET_INIT, insn, (unsigned int)target,
             (unsigned int)(target - seg0));

    if (!is_bl(insn & 0xFFFF, (insn >> 16) & 0xFFFF)) {
        LOG_ERROR("Instruction at quick_menu_init+0x%X is not a BL, refusing to hook", QMI_BL_MUSIC_WIDGET_INIT);
        return -1;
    }
    if (target < seg0 || target >= seg0_end || (target & 1) != 0) {
        LOG_ERROR("Decoded target 0x%08X is not a valid Thumb address inside seg0", (unsigned int)target);
        return -1;
    }

    log_prologue("music_widget_init", target);
    log_call_targets(seg0, quick_menu_init);

#if VQMBT_STAGE >= 2
    hook_id = taiHookFunctionOffset(&hook_ref, minfo.modid, 0, (uint32_t)(target - seg0), 1,
                                    (const void*)music_widget_init_hook);
    if (hook_id < 0) {
        LOG_ERROR("taiHookFunctionOffset returned error 0x%08X", hook_id);
        return hook_id;
    }
    LOG_INFO("Hook installed, uid=0x%08X", hook_id);
#else
    LOG_INFO("Hook disabled (stage %d)", VQMBT_STAGE);
#endif

    return 0;
}

int sce_shell_start(void) {
    LOG_INFO("Stage %d", VQMBT_STAGE);
    return resolve_and_hook();
}

int sce_shell_take_hook_notification(void** parent_out) {
#if VQMBT_STAGE >= 2
    const int hits = atomic_load(&hook_hits);
    if (hits == 0) {
        return 0;
    }

    // Hand the parent over once per quick menu build: the counter is reset so a new build re-arms it.
    const uintptr_t parent = atomic_load(&hook_parent);
    atomic_store(&hook_hits, 0);
    if (parent_out != NULL) {
        *parent_out = (void*)parent;
    }
    LOG_DEBUG(0, "Hook fired, parent=0x%08X", (unsigned int)parent);
    return 1;
#else
    (void)parent_out;
    return 0;
#endif
}

int sce_shell_stop(void) {
    if (hook_id >= 0) {
        int ret = taiHookRelease(hook_id, hook_ref);
        if (ret < 0) {
            LOG_ERROR("taiHookRelease returned error 0x%08X", ret);
            return ret;
        }
        LOG_INFO("Hook released, uid=0x%08X", hook_id);
        hook_id = -1;
        hook_ref = 0;
    }

    return 0;
}
