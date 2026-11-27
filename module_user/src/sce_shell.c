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
 * @brief SceShell hooks used to reach the Quick Menu widget tree.
 *
 * We hook exactly one function: the `bl` target inside quick_menu_init that SceShell calls for the
 * music widget (quick_menu_init + 0x1006). At that point the quick setting tiles and the brightness
 * slidebar already exist, the widget tree is stable, and the signature is known:
 *
 *     int music_widget_init(int r0, ui::Widget *parent)
 *
 * The offset table and the meaning of +0x1006 come from QuickMenuPlus, which ships this hook for
 * 3.60-3.73. We never patch instructions, so other plugins hooking the same address (QuickMenuPlus
 * does) keep working: TAI_CONTINUE() walks the whole hook chain.
 ******************************************************************************/

#include "sce_shell.h"

#include <psp2/kernel/modulemgr.h>
#include <stdbool.h>
#include <stdint.h>
#include <taihen.h>

#include "log.h"
#include "quickmenu_row.h"

/** Offset of the `bl music_widget_init` instruction inside quick_menu_init. */
#define QMI_BL_MUSIC_WIDGET_INIT 0x1006

/**
 * Continue the taiHEN hook chain.
 *
 * Equivalent to taihen.h's TAI_CONTINUE(), but keeps the hooked function's prototype: the plugin is
 * always harmless to other plugins because their hooks still run.
 */
#define VQMBT_TAI_NEXT(fn, href, ...)                                                                              \
    ({                                                                                                             \
        struct _tai_hook_user* cur_ = (struct _tai_hook_user*)(href);                                              \
        struct _tai_hook_user* next_ = (struct _tai_hook_user*)cur_->next;                                         \
        (next_ == NULL) ? ((__typeof__(&fn))cur_->old)(__VA_ARGS__) : ((__typeof__(&fn))next_->func)(__VA_ARGS__); \
    })

static tai_hook_ref_t hook_ref = 0;
static SceUID hook_id = -1;

static int music_widget_init_hook(int r0, void* parent);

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
 * Hook installed on SceShell's music widget initialisation.
 *
 * @param r0 First argument (widget container owned by the music widget).
 * @param parent Widget handed over by quick_menu_init (an ancestor of the Quick Menu box).
 * @return Whatever the rest of the chain returns.
 */
static int music_widget_init_hook(int r0, void* parent) {
    int ret = VQMBT_TAI_NEXT(music_widget_init_hook, hook_ref, r0, parent);

    LOG_DEBUG(0, "music_widget_init(r0=0x%08X, parent=%p) returned %d", r0, parent, ret);
    quickmenu_row_on_quick_menu_ready(parent);

    return ret;
}

int sce_shell_start(void) {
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
    const uintptr_t quick_menu_init = seg0 + qmi_offset;
    const uintptr_t bl_addr = quick_menu_init + QMI_BL_MUSIC_WIDGET_INIT;
    const uintptr_t target = decode_bl_target(bl_addr, *(const uint32_t*)bl_addr);

    LOG_INFO("SceShell nid=0x%08X seg0=0x%08X quick_menu_init=0x%08X music_widget_init=0x%08X", minfo.module_nid,
             (unsigned int)seg0, (unsigned int)quick_menu_init, (unsigned int)target);

    if (target < seg0 || target >= seg0 + sce_minfo.segments[0].memsz) {
        LOG_ERROR("music_widget_init target 0x%08X is outside seg0", (unsigned int)target);
        return -1;
    }

    hook_id = taiHookFunctionOffset(&hook_ref, minfo.modid, 0, (uint32_t)(target - seg0), 1,
                                    (const void*)music_widget_init_hook);
    if (hook_id < 0) {
        LOG_ERROR("taiHookFunctionOffset returned error 0x%08X", hook_id);
        return hook_id;
    }
    LOG_INFO("Hook installed, uid=0x%08X", hook_id);

    return 0;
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
