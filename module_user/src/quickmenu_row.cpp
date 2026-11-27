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
 * Threading model, copied from two plugins that are proven on real hardware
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
 *   - the worker thread must never allocate PAF memory, construct PAF objects,
 *     or touch widgets: even `new paf::common::MainThreadCall(...)` off-thread
 *     brought the shell down. MainThreadCallList is the documented way in.
 *   - the worker thread never writes to the log file.
 *   - nothing touches the Quick Menu until the quick menu overlay is actually up.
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
#include <psp2/kernel/clib.h>
#include <taihen.h>

// Linked with -nostdlib: route C++ allocation through PAF's heap.
void* operator new(size_t size) { return sce_paf_malloc(size); }

void operator delete(void* ptr) noexcept { sce_paf_free(ptr); }

void operator delete(void* ptr, size_t size) noexcept {
    (void)size;
    sce_paf_free(ptr);
}

namespace paf {
namespace common {

// MainThreadCallList::Register()/Unregister() come from <paf/common/call_list.h>: free functions in a
// namespace, callable from any thread, with the callback then running once per frame on the shell
// main thread. That is the documented way in (used by other resident SceShell plugins).

}  // namespace common
}  // namespace paf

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
const char* const UI_RESOURCE_PATH = "ur0:tai/vitaQmBTLite.rco";

const char* const TEMPLATE_ROW = "vqmbt_row_template";
const char* const ID_ROW = "vqmbt_row";
const char* const ID_TITLE = "vqmbt_title";
const char* const ID_STATUS = "vqmbt_status";
const char* const ID_BUTTON = "vqmbt_button";
const char* const ID_BUTTON_TEXT = "vqmbt_button_text";

const int LABEL_BUFFER = 128;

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

/**
 * Log helper that prefixes a phase marker.
 *
 * @param fmt Format string.
 * @param ... Format arguments.
 */
#define ROW_LOG(fmt, ...) LOG_INFO("[row] " fmt, ##__VA_ARGS__)

#if VQMBT_REORDER_ROW
/**
 * Mirror of PAF's internal child list node (see paf/std/ngp/list).
 */
struct ChildNode {
    ChildNode* prev;
    ChildNode* next;
    void* value;
};

/**
 * Extract the node pointer behind a PAF list iterator.
 *
 * @param iterator Iterator value.
 * @return Node pointer.
 */
template <typename T>
ChildNode* iterator_node(T iterator) {
    static_assert(sizeof(T) == sizeof(void*), "paf::list iterator is expected to be a single pointer");
    void* node = NULL;
    sceClibMemcpy((void*)&node, (const void*)&iterator, sizeof(node));
    return (ChildNode*)node;
}
#endif  // VQMBT_REORDER_ROW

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

#if VQMBT_REORDER_ROW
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

/**
 * Locate the list node holding `widget`.
 *
 * @param parent Container whose child list is walked.
 * @param widget Widget to find.
 * @return Node pointer or NULL.
 */
ChildNode* find_child_node(paf::ui::Widget* parent, paf::ui::Widget* widget) {
    paf::list<paf::ui::Widget*>::iterator it = parent->GetChildrenBegin();
    paf::list<paf::ui::Widget*>::iterator end = parent->GetChildrenEnd();
    for (; it != end; ++it) {
        if (*it == widget) {
            return iterator_node(it);
        }
    }
    return NULL;
}

/**
 * Move `node` directly in front of `target` inside the same list.
 *
 * @param node Node to move.
 * @param target Node to insert before.
 * @return True on success.
 */
bool relink_before(ChildNode* node, ChildNode* target) {
    if (node == NULL || target == NULL || node == target || node->next == target) {
        return node != NULL && target != NULL;
    }

    node->prev->next = node->next;
    node->next->prev = node->prev;

    node->prev = target->prev;
    node->next = target;
    target->prev->next = node;
    target->prev = node;

    return true;
}
#endif  // VQMBT_REORDER_ROW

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
        ROW_LOG("failed to load %s", UI_RESOURCE_PATH);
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
        button->SetColor(view_model.button_enabled ? paf::math::v4(1.0F, 1.0F, 1.0F, 1.0F)
                                                   : paf::math::v4(1.0F, 1.0F, 1.0F, 0.35F));
    }

    paf::ui::Widget* button_text = find_widget(row_widget, ID_BUTTON_TEXT);
    if (button_text != NULL && ui_render_button(&view_model, i18n_current_index(), buffer, LABEL_BUFFER) >= 0) {
        button_text->SetString(paf::wstring(buffer));
    }
}

/**
 * Button event handler: start the "connect every paired device" queue. Main thread only.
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
        ROW_LOG("button press ignored (bluetooth off, queue running, or nothing to connect)");
        return;
    }

    ROW_LOG("button pressed, starting the connect queue");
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
}

/**
 * Attach the button behaviour to the row that was just created. Main thread only.
 *
 * @return True when the callbacks were registered.
 */
bool register_callbacks(void) {
    paf::ui::Widget* button = find_widget(row_widget, ID_BUTTON);
    if (button == NULL) {
        ROW_LOG("row has no button (%s)", ID_BUTTON);
        return false;
    }

    button->AddEventCallback(paf::ui::Handler::CB_TOUCH_RELEASE, on_button_event, NULL);
    button->AddEventCallback(paf::ui::Handler::CB_POINT_RELEASE, on_button_event, NULL);
    button->AddEventCallback(paf::ui::Handler::CB_GESTURE_TAP, on_button_event, NULL);

    row_widget->AddEventCallback(paf::ui::Handler::CB_STATE_TERM, on_row_terminated, NULL);
    return true;
}

/**
 * Move the row in front of the brightness slidebar.
 *
 * Only compiled into the reorder build: relinking SceShell's child list is the most invasive thing
 * this plugin can do, so it ships as a separate artifact until the plain insertion is proven.
 *
 * @param box Quick Menu body box.
 */
#if VQMBT_REORDER_ROW
void reorder_row(paf::ui::Widget* box) {
    paf::ui::Widget* slider = find_first_slider(box, 0);
    if (slider == NULL) {
        ROW_LOG("no slidebar found in the box, leaving the row at the bottom");
        return;
    }

    paf::ui::Widget* slider_top = find_top_level_ancestor(box, slider);
    ROW_LOG("slidebar type=\"%s\" top=%p", slider->GetTypeName(), (void*)slider_top);
    if (slider_top == NULL) {
        return;
    }

    ChildNode* row_node = find_child_node(box, row_widget);
    ChildNode* slider_node = find_child_node(box, slider_top);
    if (row_node == NULL || slider_node == NULL || row_node->value != row_widget || slider_node->value != slider_top) {
        ROW_LOG("child list layout mismatch, not reordering");
        return;
    }

    if (!relink_before(row_node, slider_node)) {
        ROW_LOG("failed to relink the row");
        return;
    }

    ROW_LOG("row inserted in front of the brightness slidebar");
    box->UpdateSize();
    row_widget->UpdateSize();
}
#endif  // VQMBT_REORDER_ROW

/**
 * Create the row inside the Quick Menu box. Main thread only.
 *
 * @param box Quick Menu body box.
 * @return True on success.
 */
bool create_row(paf::ui::Widget* box) {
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
    reorder_row(box);
#endif

#ifndef NDEBUG
    const int32_t children = box->GetChildrenNum();
    ROW_LOG("box has %d children:", children);
    for (int32_t idx = 0; idx < children; idx++) {
        paf::ui::Widget* child = box->GetChild(idx);
        if (child == NULL) {
            continue;
        }
        ROW_LOG("  [%d] type=\"%s\" id=0x%08X children=%d", idx, child->GetTypeName(),
                (unsigned int)child->GetName().GetIDHash(), child->GetChildrenNum());
    }
#else
    (void)box;
#endif  // NDEBUG

    return register_callbacks();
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

    // The box only exists while the Quick Menu is built, so its presence is the trigger. The overlay
    // flag is logged for diagnostics but not required: on some firmwares it stays clear.
    paf::ui::Widget* box = find_box();
    if (box == NULL) {
        row_widget = NULL;
        row_box = NULL;
    } else {
        if (row_box != box || row_widget == NULL || find_widget(box, ID_ROW) == NULL) {
            row_box = box;
            row_widget = NULL;
            if (ensure_plugin() && create_row(box)) {
                bt_state_mark_dirty();
            }
        }

        if (row_widget != NULL && bt_state_take_dirty()) {
            refresh_row();
        }
    }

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
