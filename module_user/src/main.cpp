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
 * @brief Main entrypoint of the user plugin.
 *
 * Bootstrap follows GrapheneCt/PSVshellPlus (PSVshellPlus_Shell/main.cpp):
 *
 *   1. module_start only validates the install (resource file + kernel module present) and hooks one
 *      import of SceShell, sceAVConfigRegisterCallback. Nothing is loaded, no thread is created.
 *   2. When the shell calls it (shell is ready), we load our .rco on the main thread, resolve the
 *      impose root through power_manage_plugin, hook paf_system_SupportsWiredEthernet and release the
 *      first hook.
 *   3. That second hook fires when the Quick Menu opens; we then register a one-shot main thread call
 *      that builds the block. The block deletes itself when the menu closes.
 ******************************************************************************/

#include <paf.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/vshbridge.h>
#include <taihen.h>

extern "C" {
#include "bt_state.h"
#include "log.h"
#include "logfile.h"
#include "vqmbt.h"
}

#include "bt_impose.h"

/** Library/function NIDs of the two SceShell imports PSVshellPlus uses for the same job. */
#define SCE_SHELL_AVCONFIG_LIBRARY 0x79E0F03Fu
#define SCE_SHELL_AVCONFIG_FUNCTION 0xFB5E3E74u
#define SCE_SHELL_WIRED_ETHERNET_LIBRARY 0x3D643CE8u
#define SCE_SHELL_WIRED_ETHERNET_FUNCTION 0xB7CFFF5Cu

/** Offset inside the power manage root interface that holds the impose root accessor pointer. */
#define POWER_ROOT_IMPOSE_ROOT_OFFSET 0x54u

/** Where the resource package lives. */
#define UI_RESOURCE_DIR "ur0:data/vitaQmBTLite"
#define UI_RESOURCE_PATH "ur0:data/vitaQmBTLite/vitaQmBTLite.rco"

/**
 * Name of the kernel module this plugin needs.
 *
 * Passed in by CMake from `${PROJECT_NAME}`, which is what `module_kernel/exports.yml.in` uses as
 * the top-level key -- and that key is the name `_vshKernelSearchModuleByName()` expects. The
 * fallback keeps this file compilable on its own.
 */
#ifndef VQMBT_KERNEL_MODULE_NAME
#define VQMBT_KERNEL_MODULE_NAME PROJECT_NAME
#endif

/**
 * Frames the quick menu task keeps looking for the box before it gives up.
 *
 * The box does not exist on the first frames after the hook fires, so the task stays queued and
 * retries; the cap only guards against spinning forever if the menu never shows up.
 */
#define IMPOSE_RETRY_FRAMES 120

// Linked with -nostdlib: route C++ allocation through PAF's heap.
void* operator new(size_t size) { return sce_paf_malloc(size); }

void operator delete(void* ptr) noexcept { sce_paf_free(ptr); }

void operator delete(void* ptr, size_t size) noexcept {
    (void)size;
    sce_paf_free(ptr);
}

/**
 * Continue the taiHEN hook chain.
 *
 * Same shape as PSVshellPlus': the callback runs before the rest of the chain, and every other
 * plugin's hook still gets its turn.
 */
#define VQMBT_TAI_NEXT(fn, href, ...)                                                                              \
    ({                                                                                                             \
        struct _tai_hook_user* cur_ = (struct _tai_hook_user*)(href);                                              \
        struct _tai_hook_user* next_ = (struct _tai_hook_user*)cur_->next;                                         \
        (next_ == NULL) ? ((__typeof__(&fn))cur_->old)(__VA_ARGS__) : ((__typeof__(&fn))next_->func)(__VA_ARGS__); \
    })

namespace {

using GetImposeRootFn = paf::ui::Widget* (*)();

tai_hook_ref_t g_hook_ref[2];
SceUID g_hook_id[2] = {-1, -1};

paf::Plugin* g_plugin = NULL;
paf::ui::Widget* g_impose_root = NULL;
bool g_startup_done = false;
bool g_block_pending = false;
uint32_t g_impose_frames = 0;

/**
 * Log helper that prefixes the layer marker.
 *
 * @param fmt Format string.
 * @param ... Format arguments.
 */
#define MAIN_LOG(fmt, ...) LOG_INFO("[main] " fmt, ##__VA_ARGS__)

/**
 * Make sure the resource directory exists.
 */
void ensure_resource_dir() {
    int ret = sceIoMkdir(UI_RESOURCE_DIR, 0777);
    if (ret < 0) {
        LOG_DEBUG(0, "sceIoMkdir(%s) returned 0x%08X", UI_RESOURCE_DIR, ret);
    }
}

/**
 * Whether a file can be opened for reading.
 *
 * @param path File to check.
 * @return True when it exists.
 */
bool file_exists(const char* path) {
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) {
        return false;
    }
    sceIoClose(fd);
    return true;
}

/**
 * Called by PAF once our resource plugin finished starting.
 *
 * @param plugin Our plugin.
 */
void on_plugin_started(paf::Plugin* plugin) {
    g_plugin = plugin;
    MAIN_LOG("resource plugin started: %p", (void*)plugin);
}

/**
 * Load our resource plugin and resolve the impose root. Main thread only.
 *
 * @return True on success.
 */
bool load_ui() {
    ensure_resource_dir();

    paf::Plugin::InitParam init_param;
    init_param.name = "vitaQmBTLite_ui";
    init_param.caller_name = "__main__";
    init_param.resource_file = UI_RESOURCE_PATH;
    init_param.start_func = on_plugin_started;

    MAIN_LOG("loading %s", UI_RESOURCE_PATH);
    paf::Plugin::LoadSync(init_param);
    if (g_plugin == NULL) {
        MAIN_LOG("resource plugin did not start");
        return false;
    }

    paf::Plugin* power_manage = paf::Plugin::Find("power_manage_plugin");
    if (power_manage == NULL) {
        MAIN_LOG("power_manage_plugin not found");
        return false;
    }

    void* power_root = power_manage->GetInterface(1);
    if (power_root == NULL) {
        MAIN_LOG("power_manage_plugin has no interface 1");
        return false;
    }

    // Slot +0x54 stores a function pointer; dereference as a pointer-to-function-pointer so the
    // CPU loads the target address from memory instead of jumping into power_root's table data.
    const GetImposeRootFn get_impose_root = *reinterpret_cast<const GetImposeRootFn*>(
        reinterpret_cast<uintptr_t>(power_root) + POWER_ROOT_IMPOSE_ROOT_OFFSET);
    if (get_impose_root == NULL) {
        MAIN_LOG("power manage root has no impose root accessor");
        return false;
    }

    g_impose_root = get_impose_root();
    if (g_impose_root == NULL) {
        MAIN_LOG("impose root unavailable");
        return false;
    }

    MAIN_LOG("impose root resolved: %p", (void*)g_impose_root);
    return true;
}

/**
 * One-shot main thread task: build the block for the Quick Menu that just opened.
 *
 * Stays registered until the block exists: the box is not there on the first frames, so returning
 * early (without Unregister) simply means "try again next frame", exactly like PSVshellPlus'
 * coreSetImposeTask.
 *
 * @param arg Unused.
 */
void impose_task(void* arg) {
    (void)arg;

    if (++g_impose_frames > IMPOSE_RETRY_FRAMES) {
        MAIN_LOG("giving up: the quick menu box did not show up within %d frames", IMPOSE_RETRY_FRAMES);
        g_block_pending = false;
        paf::common::MainThreadCallList::Unregister(impose_task, NULL);
        return;
    }

    if (g_plugin == NULL || g_impose_root == NULL) {
        MAIN_LOG("cannot build the block: plugin=%p root=%p", (void*)g_plugin, (void*)g_impose_root);
        g_block_pending = false;
        paf::common::MainThreadCallList::Unregister(impose_task, NULL);
        return;
    }

    paf::ui::Widget* box = g_impose_root->FindChild(paf::IDParam(vitaqmbt::kQuickMenuBoxId));
    if (box == NULL) {
        // "No Unregister, no clearing g_block_pending": keep the task queued for the next frame.
        return;
    }

    // The hook can fire more than once while the menu is open, so never inject a second block.
    if (box->FindChild(paf::IDParam(vitaqmbt::kIdRowDevices)) != NULL) {
        MAIN_LOG("block already present in the quick menu box");
        g_block_pending = false;
        paf::common::MainThreadCallList::Unregister(impose_task, NULL);
        return;
    }

    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory) the block owns itself, like PSVshellPlus'
    vitaqmbt::BtImpose* impose = new vitaqmbt::BtImpose(g_plugin, g_impose_root, box);
    if (impose->failed()) {
        // Never leak a half-built block; the next menu open retries from scratch.
        MAIN_LOG("block construction failed, dropping it");
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory) matches the delete in BtImpose::update()
        delete impose;
        g_block_pending = false;
        paf::common::MainThreadCallList::Unregister(impose_task, NULL);
        return;
    }

    MAIN_LOG("block injected after %u frames", g_impose_frames);
    g_block_pending = false;
    paf::common::MainThreadCallList::Unregister(impose_task, NULL);
}

/**
 * Hook of paf_system_SupportsWiredEthernet: SceShell calls it when the Quick Menu opens.
 *
 * @return The original answer.
 */
bool paf_system_supports_wired_ethernet_patched() {
    if (!g_block_pending && g_impose_root != NULL) {
        g_block_pending = true;
        g_impose_frames = 0;
        paf::common::MainThreadCallList::Register(impose_task, NULL);
    }
    return VQMBT_TAI_NEXT(paf_system_supports_wired_ethernet_patched, g_hook_ref[1]);
}

/**
 * Hook of sceAVConfigRegisterCallback: the shell is far enough along to load plugins on its main
 * thread. Loads the resource plugin, resolves the impose root, installs the second hook and drops
 * this one.
 *
 * @param cbid Callback UID passed through.
 * @param a2 Second argument passed through.
 * @return Whatever the rest of the chain returns.
 */
int sce_avconfig_register_callback_patched(SceUID cbid, int a2) {
    if (!g_startup_done) {
        g_startup_done = true;
        if (load_ui()) {
            g_hook_id[1] = taiHookFunctionImport(&g_hook_ref[1], "SceShell", SCE_SHELL_WIRED_ETHERNET_LIBRARY,
                                                 SCE_SHELL_WIRED_ETHERNET_FUNCTION,
                                                 (const void*)paf_system_supports_wired_ethernet_patched);
            MAIN_LOG("ethernet hook uid=0x%08X", g_hook_id[1]);
        }
    }

    // Continue the hook chain before releasing g_hook_id[0] so g_hook_ref[0] is still valid.
    const int orig_ret = VQMBT_TAI_NEXT(sce_avconfig_register_callback_patched, g_hook_ref[0], cbid, a2);

    if (g_hook_id[0] >= 0) {
        int ret = taiHookRelease(g_hook_id[0], g_hook_ref[0]);
        MAIN_LOG("released startup hook (0x%08X)", ret);
        g_hook_id[0] = -1;
    }

    return orig_ret;
}

}  // namespace

extern "C" {

/**
 * Module start. Only validates the install and hooks one SceShell import.
 *
 * @param args The size of the arguments passed to the module.
 * @param argp A pointer to the arguments passed to the module.
 * @return SCE_KERNEL_START_SUCCESS, or SCE_KERNEL_START_NO_RESIDENT to leave the shell alone.
 */
int module_start(SceSize args, const void* argp) {
    (void)args;
    (void)argp;

    logfile_init();
    MAIN_LOG("starting (ABI %d)", VQMBT_ABI_VERSION);

    if (!file_exists(UI_RESOURCE_PATH)) {
        MAIN_LOG("%s is missing, staying resident-free", UI_RESOURCE_PATH);
        return SCE_KERNEL_START_NO_RESIDENT;
    }

    int opt[2] = {0, 0};
    const int kernel_module = _vshKernelSearchModuleByName(VQMBT_KERNEL_MODULE_NAME, opt);
    if (kernel_module <= 0) {
        MAIN_LOG("_vshKernelSearchModuleByName(\"%s\") returned 0x%08X, staying resident-free", VQMBT_KERNEL_MODULE_NAME,
                 (unsigned int)kernel_module);
        return SCE_KERNEL_START_NO_RESIDENT;
    }
    MAIN_LOG("kernel module %s present (uid 0x%08X)", VQMBT_KERNEL_MODULE_NAME, (unsigned int)kernel_module);

    g_hook_id[0] =
        taiHookFunctionImport(&g_hook_ref[0], "SceShell", SCE_SHELL_AVCONFIG_LIBRARY, SCE_SHELL_AVCONFIG_FUNCTION,
                              (const void*)sce_avconfig_register_callback_patched);
    if (g_hook_id[0] < 0) {
        MAIN_LOG("startup hook failed: 0x%08X", g_hook_id[0]);
        return SCE_KERNEL_START_SUCCESS;  // The shell must keep booting.
    }
    MAIN_LOG("startup hook uid=0x%08X", g_hook_id[0]);

    return SCE_KERNEL_START_SUCCESS;
}

/**
 * Module stop.
 *
 * @param args The size of the arguments passed to the module.
 * @param argp A pointer to the arguments passed to the module.
 * @return SCE_KERNEL_STOP_SUCCESS.
 */
int module_stop(SceSize args, const void* argp) {
    (void)args;
    (void)argp;

    if (g_block_pending) {
        paf::common::MainThreadCallList::Unregister(impose_task, NULL);
        g_block_pending = false;
    }

    bt_state_worker_stop();

    if (g_hook_id[0] >= 0) {
        taiHookRelease(g_hook_id[0], g_hook_ref[0]);
        g_hook_id[0] = -1;
    }
    if (g_hook_id[1] >= 0) {
        taiHookRelease(g_hook_id[1], g_hook_ref[1]);
        g_hook_id[1] = -1;
    }

    return SCE_KERNEL_STOP_SUCCESS;
}

}  // extern "C"
