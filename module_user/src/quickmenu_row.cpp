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
 * @brief The bluetooth row injected into the PS Vita Quick Menu.
 *
 * Threading model, copied from plugins that are proven on real hardware
 * (QuickMenuReborn and devnoname120/livearea-search):
 *
 *   worker thread (ours)          main thread (shell)
 *   ---------------------------   ------------------------------------------------
 *   taiGetModuleInfo() polling    MainThreadCallList::Register()'d frame callback
 *   _sceAppMgrGetAppState()       Plugin::Find / GetInterface / FindChild
 *   kernel event ring buffer      Plugin::LoadSync of our .rco
 *   atomics only                  widget creation, labels, callbacks, logging
 *
 * Hard rules that came out of hardware bisecting:
 *   - the worker thread must never allocate PAF memory, construct PAF objects or
 *     touch widgets (even `new paf::common::MainThreadCall(...)` off-thread took
 *     the shell down);
 *   - the worker thread never writes to the log file;
 *   - siblings are reordered with PAF's own SetBehind(), never by editing the
 *     child list by hand.
 ******************************************************************************/

extern "C" {
#include "quickmenu_row.h"

#include "bt_state.h"
#include "i18n.h"
#include "log.h"
#include "ui_state.h"
#include "vqmbt.h"
}

#include <paf.h>
#include <psp2/appmgr.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <taihen.h>

// Linked with -nostdlib: route C++ allocation through PAF's heap.
void* operator new(size_t size) { return sce_paf_malloc(size); }

void operator delete(void* ptr) noexcept { sce_paf_free(ptr); }

void operator delete(void* ptr, size_t size) noexcept {
    (void)size;
    sce_paf_free(ptr);
}

/** Quick Menu body box. Everything in the menu is stacked inside it. */
#define QUICK_MENU_BOX_ID 0x0EE0C8AFu

/** Offset inside the power manage root interface that returns the impose root widget. */
#define POWER_ROOT_IMPOSE_ROOT_OFFSET 0x54

/** Version tag used with _sceAppMgrGetAppState(), as used by other 3.65 shell plugins. */
#define APPMGR_STATE_VERSION 0x03600011u

/** Frames to wait after registering before touching anything (the shell is still settling). */
#define WARMUP_FRAMES 30

/** Frames between heartbeat log lines (~10 s at 60 fps). */
#define HEARTBEAT_FRAMES 600

namespace {

const char* const UI_PLUGIN_NAME = "vitaQmBTLite_ui";
const char* const UI_RESOURCE_DIR = "ur0:data/vitaQmBTLite";
const char* const UI_RESOURCE_PATH = "ur0:data/vitaQmBTLite/vitaQmBTLite.rco";
const char* const UI_RESOURCE_PATH_LEGACY = "ur0:tai/vitaQmBTLite.rco";

const char* const TEMPLATE_ROW = "vqmbt_row_template";
const char* const ID_ROW = "vqmbt_row";
const char* const ID_TITLE = "vqmbt_title";
const char* const ID_STATUS = "vqmbt_status";
const char* const ID_BUTTON = "vqmbt_button";
const char* const ID_BUSY = "vqmbt_busy";

/** System separator plane, as created by PSVshellPlus inside the Quick Menu box. */
#define SEPARATOR_NAME_ID 0x7AC075F7u
#define SEPARATOR_STYLE_ID 0x26C7781Eu

/** Size of a Quick Menu separator, in pixels. */
#define SEPARATOR_WIDTH 835.0F
#define SEPARATOR_HEIGHT 20.0F

const int LABEL_BUFFER = 128;

/** Frames to wait before retrying a failed row creation (avoids log spam). */
const unsigned int CREATE_RETRY_FRAMES = 120;

/** Worker phase, driven from the worker thread. */
enum WorkerPhase : int {
    PHASE_WAIT_PAF = 0,    // waiting for ScePaf to be loadable
    PHASE_FRAME_CALLBACK,  // frame callback registered, polling appmgr
};

/** Result of the per-frame Quick Menu lookup, for logging. */
enum BoxState : int {
    BOX_NO_PLUGIN = 0,  // power_manage_plugin not loaded yet
    BOX_NO_IFACE,       // it has no interface 1
    BOX_NO_ROOT,        // no impose root accessor, or it returned NULL
    BOX_NO_BOX,         // impose root has no Quick Menu box right now
    BOX_OK,             // box found
};

typedef paf::ui::Widget* (*ImposeRootFn)();

volatile int worker_phase = PHASE_WAIT_PAF;
int g_overlay_up = 0;
int g_appmgr_result = 0;
int g_frame_callback_active = 0;
unsigned int g_frames_handled = 0;

paf::Plugin* ui_plugin = NULL;
paf::ui::Widget* row_widget = NULL;
paf::ui::Widget* row_box = NULL;
ImposeRootFn impose_root_fn = NULL;
bool language_ready = false;
int logged_overlay = -1;
int logged_box_state = -1;
unsigned int local_frames = 0;
unsigned int last_create_attempt = 0;

/**
 * Log helper that prefixes a phase marker.
 *
 * @param fmt Format string.
 * @param ... Format arguments.
 */
#define ROW_LOG(fmt, ...) LOG_INFO("[row] " fmt, ##__VA_ARGS__)

/**
 * Look up a widget by resource id.
 *
 * @param root Subtree to search (recursive).
 * @param id Resource id as written in the xml.
 * @return Widget or NULL.
 */
paf::ui::Widget* find_widget(paf::ui::Widget* root, const char* id) {
    if (root == NULL || id == NULL) {
        return NULL;
    }
    return root->FindChild(paf::IDParam(id));
}

/**
 * Whether a widget is a slider-like control (the brightness slidebar).
 *
 * @param widget Widget to test.
 * @return True for slidebar/progressbar widgets.
 */
bool is_slider(paf::ui::Widget* widget) {
    if (widget == NULL) {
        return false;
    }
    const char* type = widget->GetTypeName();
    if (type == NULL) {
        return false;
    }

    const char* const needles[] = {"slidebar", "progressbar"};
    for (const char* needle : needles) {
        for (const char* haystack = type; *haystack != '\0'; ++haystack) {
            const char* h = haystack;
            const char* n = needle;
            while (*h != '\0' && *n != '\0' && *h == *n) {
                ++h;
                ++n;
            }
            if (*n == '\0') {
                return true;
            }
        }
    }

    return false;
}

/**
 * Depth first search for the first slider-like widget, in child order.
 *
 * @param parent Subtree to search.
 * @param depth Current recursion depth (guards against pathological trees).
 * @return Slider widget or NULL.
 */
paf::ui::Widget* find_first_slider(paf::ui::Widget* parent, int depth) {
    if (parent == NULL || depth > 8) {
        return NULL;
    }

    const int32_t children = parent->GetChildrenNum();
    for (int32_t idx = 0; idx < children; idx++) {
        paf::ui::Widget* child = parent->GetChild(idx);
        if (child == NULL) {
            continue;
        }
        if (is_slider(child)) {
            return child;
        }
        paf::ui::Widget* found = find_first_slider(child, depth + 1);
        if (found != NULL) {
            return found;
        }
    }

    return NULL;
}

/**
 * Find the direct child of `root` that contains `descendant`.
 *
 * @param root Container whose children are examined.
 * @param descendant Widget to look for.
 * @return Direct child of root, or NULL when descendant is not under root.
 */
paf::ui::Widget* find_top_level_ancestor(paf::ui::Widget* root, paf::ui::Widget* descendant) {
    if (root == NULL || descendant == NULL) {
        return NULL;
    }

    const int32_t children = root->GetChildrenNum();
    for (int32_t idx = 0; idx < children; idx++) {
        paf::ui::Widget* child = root->GetChild(idx);
        if (child == descendant) {
            return child;
        }
        if (child != NULL && child->FindChild(descendant) != NULL) {
            return child;
        }
    }

    return NULL;
}

#ifndef VQMBT_DUMP_GEOMETRY
#define VQMBT_DUMP_GEOMETRY 0
#endif

#if VQMBT_DUMP_GEOMETRY
#ifndef NDEBUG
/**
 * Read one component out of a PAF vector.
 *
 * The bundled `paf::math::v4` only exposes its components through an opaque struct, but the layout is
 * four floats, so a plain index read is safe.
 *
 * @param vector Vector to read.
 * @param index Component index (0..3).
 * @return Component value.
 */
float vec_at(const void* vector, int index) { return reinterpret_cast<const float*>(vector)[index]; }
#endif  // NDEBUG

/**
 * Log a widget and (optionally) its subtree with geometry.
 *
 * Compiled in only for the diagnostic geometry variant: it calls GetPos/GetSize, and one bad argument
 * there is enough to take the shell down, so it never runs in the normal builds.
 *
 * @param tag Label for the log line.
 * @param widget Widget to dump.
 * @param depth How many levels of children to include.
 */
void dump_tree(const char* tag, paf::ui::Widget* widget, int depth) {
    if (widget == NULL) {
        ROW_LOG("%s: <null>", tag);
        return;
    }

    const void* size = widget->GetSize(0);
    const paf::math::v4 pos_value = widget->GetPos(0, NULL, paf::math::v4(0.0F, 0.0F, 0.0F, 0.0F));
    ROW_LOG("%s type=\"%s\" id=0x%08X size=(%.1f,%.1f) pos=(%.1f,%.1f) children=%d", tag, widget->GetTypeName(),
            (unsigned int)widget->GetName().GetIDHash(), vec_at(size, 0), vec_at(size, 1), vec_at(&pos_value, 0),
            vec_at(&pos_value, 1), widget->GetChildrenNum());

    if (depth <= 0) {
        return;
    }
    const int32_t children = widget->GetChildrenNum();
    for (int32_t idx = 0; idx < children; idx++) {
        char child_tag[32];
        sceClibSnprintf(child_tag, sizeof(child_tag), "%s/%d", tag, idx);
        dump_tree(child_tag, widget->GetChild(idx), depth - 1);
    }
}
#else
/**
 * Geometry dump stub for builds without it.
 *
 * @param tag Unused.
 * @param widget Unused.
 * @param depth Unused.
 */
void dump_tree(const char* tag, paf::ui::Widget* widget, int depth) {
    (void)tag;
    (void)widget;
    (void)depth;
}
#endif  // VQMBT_DUMP_GEOMETRY

/**
 * Human readable name of a box lookup state.
 *
 * @param state State value.
 * @return Static string.
 */
const char* box_state_name(int state) {
    switch (state) {
        case BOX_NO_PLUGIN:
            return "power_manage_plugin not loaded";
        case BOX_NO_IFACE:
            return "power_manage_plugin has no interface 1";
        case BOX_NO_ROOT:
            return "impose root unavailable";
        case BOX_NO_BOX:
            return "impose root has no quick menu box";
        case BOX_OK:
        default:
            return "quick menu box found";
    }
}

/**
 * Look up the Quick Menu body box, logging whenever the outcome changes. Main thread only.
 *
 * The impose root is reached the way QuickMenuReborn does it:
 * power_manage_plugin -> GetInterface(1) -> slot +0x54 -> root widget.
 *
 * @return Box widget, or NULL when the Quick Menu is not built right now.
 */
paf::ui::Widget* find_box(void) {
    int state = BOX_NO_PLUGIN;
    paf::ui::Widget* box = NULL;

    paf::Plugin* power_manage = paf::Plugin::Find("power_manage_plugin");
    if (power_manage != NULL) {
        state = BOX_NO_IFACE;
        void* power_root = power_manage->GetInterface(1);
        if (power_root != NULL) {
            state = BOX_NO_ROOT;
            if (impose_root_fn == NULL) {
                impose_root_fn = *reinterpret_cast<ImposeRootFn*>(reinterpret_cast<uintptr_t>(power_root) +
                                                                  POWER_ROOT_IMPOSE_ROOT_OFFSET);
            }
            if (impose_root_fn != NULL) {
                state = BOX_NO_BOX;
                paf::ui::Widget* root = impose_root_fn();
                if (root != NULL) {
                    if (root->GetName().GetIDHash() == QUICK_MENU_BOX_ID) {
                        box = root;
                    } else {
                        box = root->FindChild(paf::IDParam((uint32_t)QUICK_MENU_BOX_ID));
                    }
                    if (box != NULL) {
                        state = BOX_OK;
                    }
                }
            }
        }
    }

    if (state != logged_box_state) {
        logged_box_state = state;
        ROW_LOG("box state: %s", box_state_name(state));
    }

    return box;
}

/**
 * Make sure our resource directory exists. Main thread only, once.
 */
void ensure_resource_dir(void) {
    int ret = sceIoMkdir(UI_RESOURCE_DIR, 0777);
    if (ret < 0 && ret != 0x80010011) {  // 0x80010011 = SCE_ERROR_ERRNO_EEXIST
        LOG_DEBUG(0, "sceIoMkdir(%s) returned 0x%08X", UI_RESOURCE_DIR, ret);
    }
}

/**
 * Load our resource plugin if it is not loaded yet. Main thread only.
 *
 * @return True when the plugin is usable.
 */
bool ensure_plugin(void) {
    if (ui_plugin != NULL) {
        return true;
    }

    ui_plugin = paf::Plugin::Find(UI_PLUGIN_NAME);
    if (ui_plugin != NULL) {
        return true;
    }

    ensure_resource_dir();

    paf::Plugin::InitParam init_param;
    init_param.name = UI_PLUGIN_NAME;
    init_param.caller_name = "__main__";
    init_param.resource_file = UI_RESOURCE_PATH;
    init_param.init_func = NULL;
    init_param.start_func = NULL;
    init_param.stop_func = NULL;
    init_param.exit_func = NULL;

    ROW_LOG("loading %s", UI_RESOURCE_PATH);
    paf::Plugin::LoadSync(init_param);
    ui_plugin = paf::Plugin::Find(UI_PLUGIN_NAME);
    if (ui_plugin == NULL) {
        // Older installs keep the .rco next to the plugins; try that before giving up.
        ROW_LOG("retrying with %s", UI_RESOURCE_PATH_LEGACY);
        init_param.resource_file = UI_RESOURCE_PATH_LEGACY;
        paf::Plugin::LoadSync(init_param);
        ui_plugin = paf::Plugin::Find(UI_PLUGIN_NAME);
    }
    if (ui_plugin == NULL) {
        ROW_LOG("failed to load the resource plugin");
        return false;
    }

    ROW_LOG("resource plugin loaded");
    return true;
}

/**
 * Apply the current bluetooth state to the row labels. Main thread only.
 */
void refresh_row(void) {
    if (row_widget == NULL) {
        return;
    }

    if (!language_ready) {
        i18n_init();
        language_ready = true;
        ROW_LOG("system language index %d", i18n_current_index());
    }

    BtRenderState state;
    bt_state_query(&state);

    UiViewModel view_model;
    ui_compute(&state.ui, &view_model);

    wchar_t buffer[LABEL_BUFFER];

    paf::ui::Widget* title = find_widget(row_widget, ID_TITLE);
    if (title != NULL) {
        title->SetString(paf::wstring(i18n_current(I18N_TITLE)));
    }

    paf::ui::Widget* status = find_widget(row_widget, ID_STATUS);
    if (status != NULL && ui_render_status(&view_model, i18n_current_index(), buffer, LABEL_BUFFER) >= 0) {
        status->SetString(paf::wstring(buffer));
    }

    paf::ui::Widget* button = find_widget(row_widget, ID_BUTTON);
    if (button != NULL) {
        if (ui_render_button(&view_model, i18n_current_index(), buffer, LABEL_BUFFER) >= 0) {
            button->SetString(paf::wstring(buffer));
        }
        // Dim the whole action while it must not react.
        button->SetColor(view_model.button_enabled ? paf::math::v4(1.0F, 1.0F, 1.0F, 1.0F)
                                                   : paf::math::v4(1.0F, 1.0F, 1.0F, 0.4F));
    }

    // Busy indicator spins only while the queue runs.
    paf::ui::Widget* busy = find_widget(row_widget, ID_BUSY);
    if (busy != NULL) {
        if (view_model.busy) {
            busy->Show();
        } else {
            busy->Hide();
        }
    }
}

/**
 * Action handler: start the "connect every paired device" queue. Main thread only.
 *
 * @param type Event type.
 * @param self Widget that received the event.
 * @param event Event details.
 * @param userdata Unused.
 */
void on_button_event(int32_t type, paf::ui::Handler* self, paf::ui::Event* event, void* userdata) {
    (void)type;
    (void)self;
    (void)event;
    (void)userdata;

    BtRenderState state;
    bt_state_query(&state);

    UiViewModel view_model;
    ui_compute(&state.ui, &view_model);
    if (!view_model.button_enabled) {
        ROW_LOG("action ignored (bluetooth off, queue running, or nothing to connect)");
        return;
    }

    ROW_LOG("action triggered, starting the connect queue");
    int ret = kvqmbt_queue_start();
    if (ret < 0) {
        LOG_ERROR("kvqmbt_queue_start returned error 0x%08X", ret);
    }

    bt_state_mark_dirty();
    refresh_row();
}

/**
 * Row destroyed handler: the Quick Menu (and with it our row) is going away.
 *
 * @param type Event type.
 * @param self Widget that received the event.
 * @param event Event details.
 * @param userdata Unused.
 */
void on_row_terminated(int32_t type, paf::ui::Handler* self, paf::ui::Event* event, void* userdata) {
    (void)type;
    (void)self;
    (void)event;
    (void)userdata;

    ROW_LOG("row destroyed, quick menu closed");
    row_widget = NULL;
    row_box = NULL;
}

/**
 * Attach the tap behaviour to the row. Main thread only.
 *
 * @return True when the callbacks were registered.
 */
bool register_callbacks(void) {
    paf::ui::Widget* button = find_widget(row_widget, ID_BUTTON);
    if (button == NULL) {
        ROW_LOG("row has no action widget (%s)", ID_BUTTON);
        return false;
    }

    button->AddEventCallback(paf::ui::Handler::CB_TOUCH_RELEASE, on_button_event, NULL);
    button->AddEventCallback(paf::ui::Handler::CB_POINT_RELEASE, on_button_event, NULL);
    button->AddEventCallback(paf::ui::Handler::CB_GESTURE_TAP, on_button_event, NULL);

    row_widget->AddEventCallback(paf::ui::Handler::CB_STATE_TERM, on_row_terminated, NULL);
    return true;
}

/**
 * Index of a widget among the box children, or -1.
 *
 * @param box Container.
 * @param widget Widget to look for.
 * @return Index or -1.
 */
#if VQMBT_REORDER_ROW
int32_t child_index(paf::ui::Widget* box, paf::ui::Widget* widget) {
    const int32_t children = box->GetChildrenNum();
    for (int32_t idx = 0; idx < children; idx++) {
        if (box->GetChild(idx) == widget) {
            return idx;
        }
    }
    return -1;
}
#endif  // VQMBT_REORDER_ROW

/**
 * Move the row in front of the brightness slidebar. Only built into the reorder variant.
 *
 * `SetParent(box, sibling, flag)` is the documented way to change a child's position in the parent's
 * child list; the flag semantics are not documented, so both values are tried and the result is
 * verified by index before the next one is used.
 *
 * @param box Quick Menu body box.
 */
#if VQMBT_REORDER_ROW
void move_row_before_slider(paf::ui::Widget* box) {
    paf::ui::Widget* slider = find_first_slider(box, 0);
    if (slider == NULL) {
        ROW_LOG("no slidebar in the box, leaving the row at the bottom");
        return;
    }

    paf::ui::Widget* slider_top = find_top_level_ancestor(box, slider);
    if (slider_top == NULL) {
        ROW_LOG("slidebar %p is not a direct box child, leaving the row at the bottom", (void*)slider);
        return;
    }

    const int32_t slider_idx = child_index(box, slider_top);
    ROW_LOG("slidebar group is box child #%d, row starts at #%d", slider_idx, child_index(box, row_widget));

    for (int32_t flag = 0; flag <= 1; flag++) {
        int32_t ret = row_widget->SetParent(box, slider_top, flag);
        const int32_t row_idx = child_index(box, row_widget);
        ROW_LOG("SetParent(flag=%d) returned 0x%08X, row is now #%d", flag, ret, row_idx);
        if (row_idx >= 0 && row_idx == (slider_idx - 1)) {
            ROW_LOG("row is placed directly in front of the brightness slidebar");
            return;
        }
    }

    ROW_LOG("SetParent did not reorder the row; leaving it where it is");
}
#endif  // VQMBT_REORDER_ROW

/**
 * Create a native Quick Menu separator in front of our row.
 *
 * PSVshellPlus creates these with the impose plugin's own separator style, which is what makes them
 * look identical to the built-in lines:
 *   imposePlugin->CreateWidget(box, "plane", 0x7AC075F7, 0x26C7781E) + SetSize(835, 20)
 *
 * @param box Quick Menu body box.
 */
void create_separator(paf::ui::Widget* box) {
    paf::Plugin* impose = paf::Plugin::Find("impose_plugin");
    if (impose == NULL) {
        ROW_LOG("impose_plugin not found, no separator");
        return;
    }

    paf::ui::Widget* separator = impose->CreateWidget(box, "plane", paf::IDParam((uint32_t)SEPARATOR_NAME_ID),
                                                      paf::IDParam((uint32_t)SEPARATOR_STYLE_ID));
    if (separator == NULL) {
        ROW_LOG("separator creation failed");
        return;
    }

    separator->SetSize(paf::math::v4(SEPARATOR_WIDTH, SEPARATOR_HEIGHT, 0.0F, 0.0F));
    ROW_LOG("separator created");
}

/**
 * Create the row inside the Quick Menu box. Main thread only.
 *
 * The separator goes in first so the row ends up below it, exactly like PSVshellPlus lays out its
 * block.
 *
 * @param box Quick Menu body box.
 * @return True on success.
 */
bool create_row(paf::ui::Widget* box) {
    last_create_attempt = local_frames;

    create_separator(box);

    // TemplateOpenParam's constructor is not exported by ScePaf; a zeroed instance is equivalent to
    // "no page event handlers", which is all we need.
    alignas(8) unsigned char template_param_storage[sizeof(paf::Plugin::TemplateOpenParam)] = {0};
    const paf::Plugin::TemplateOpenParam& template_param =
        *reinterpret_cast<const paf::Plugin::TemplateOpenParam*>(template_param_storage);

    int32_t ret = ui_plugin->TemplateOpen(box, paf::IDParam(TEMPLATE_ROW), template_param);
    ROW_LOG("TemplateOpen returned 0x%08X", ret);

    row_widget = find_widget(box, ID_ROW);
    if (row_widget == NULL) {
        ROW_LOG("row widget was not created (missing %s?)", ID_ROW);
        return false;
    }

#if VQMBT_REORDER_ROW
    move_row_before_slider(box);
#endif

    if (!register_callbacks()) {
        return false;
    }

    // Geometry dump: lets the layout be corrected from a log instead of by trial and error.
    dump_tree("row", row_widget, 1);
    paf::ui::Widget* slider = find_first_slider(box, 0);
    if (slider != NULL) {
        dump_tree("system-row", find_top_level_ancestor(box, slider), 1);
    }

    return true;
}

/**
 * Keep the row in sync with the currently open Quick Menu.
 */
void service_row(void) {
    // Cheap path: while our row is alive, only re-check that the box still owns it. The expensive
    // impose-root walk is skipped, which keeps the per-frame cost negligible.
    if (row_widget != NULL && row_box != NULL) {
        if (find_widget(row_box, ID_ROW) != row_widget) {
            row_widget = NULL;
            row_box = NULL;
            return;
        }
        if (bt_state_take_dirty()) {
            refresh_row();
        }
        return;
    }

    if ((local_frames - last_create_attempt) < CREATE_RETRY_FRAMES) {
        return;
    }

    paf::ui::Widget* box = find_box();
    if (box == NULL) {
        return;
    }

    row_box = box;
    row_widget = NULL;
    if (!ensure_plugin() || !create_row(box)) {
        return;
    }

    bt_state_mark_dirty();
    if (bt_state_take_dirty()) {
        refresh_row();
    }
}

/**
 * Per-frame main thread callback. Registered by the worker thread.
 *
 * @param userdata Unused.
 */
void frame_callback(void* userdata) {
    (void)userdata;

    local_frames++;
    if (local_frames < WARMUP_FRAMES) {
        return;
    }

    const bool up = (__atomic_load_n(&g_overlay_up, __ATOMIC_ACQUIRE) != 0);
    if ((int)up != logged_overlay) {
        logged_overlay = (int)up;
        if (up) {
            ROW_LOG("quick menu overlay shown (appmgr=0x%08X)",
                    (unsigned)__atomic_load_n(&g_appmgr_result, __ATOMIC_RELAXED));
        } else {
            ROW_LOG("quick menu overlay hidden");
        }
    }

    service_row();

    if ((local_frames % HEARTBEAT_FRAMES) == 0) {
        ROW_LOG("heartbeat: frames=%u overlay=%d appmgr=0x%08X box_state=%s row=%p", local_frames, (int)up,
                (unsigned)__atomic_load_n(&g_appmgr_result, __ATOMIC_RELAXED), box_state_name(logged_box_state),
                (void*)row_widget);
    }

    __atomic_store_n(&g_frames_handled, local_frames, __ATOMIC_RELAXED);
}

/**
 * Whether a module is loaded. taiHEN call: safe from any thread.
 *
 * @param name Module name.
 * @return True when taiGetModuleInfo() succeeds.
 */
bool module_ready(const char* name) {
    tai_module_info_t info;
    info.size = sizeof(info);
    return taiGetModuleInfo(name, &info) >= 0;
}

}  // namespace

extern "C" void quickmenu_row_worker_tick(void) {
    if ((WorkerPhase)worker_phase == PHASE_WAIT_PAF) {
        if (!module_ready("ScePaf")) {
            return;
        }
        // Safe from this thread: MainThreadCallList only queues, the callback runs on the shell main
        // thread. Registering from a thread is what other resident shell plugins do.
        paf::common::MainThreadCallList::Register(frame_callback, NULL);
        __atomic_store_n(&g_frame_callback_active, 1, __ATOMIC_RELEASE);
        worker_phase = PHASE_FRAME_CALLBACK;
        return;
    }

    // Cheap syscall, no PAF: is a system UI overlay (the quick menu) on screen?
    SceAppMgrAppState state;
    sceClibMemset(&state, 0, sizeof(state));
    const int result = _sceAppMgrGetAppState(&state, sizeof(state), APPMGR_STATE_VERSION);
    __atomic_store_n(&g_appmgr_result, result, __ATOMIC_RELAXED);
    const int overlaid = (result >= 0) ? (int)(state.isSystemUiOverlaid != 0) : 0;
    __atomic_store_n(&g_overlay_up, overlaid, __ATOMIC_RELEASE);
}

extern "C" void quickmenu_row_stop(void) {
    if (__atomic_exchange_n(&g_frame_callback_active, 0, __ATOMIC_ACQ_REL) == 0) {
        return;
    }
    paf::common::MainThreadCallList::Unregister(frame_callback, NULL);
}

extern "C" int quickmenu_row_worker_ready(void) { return worker_phase == PHASE_FRAME_CALLBACK ? 1 : 0; }
