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
 * Reaching the Quick Menu without hooks, the same way QuickMenuReborn does it:
 *
 *   Plugin::Find("power_manage_plugin")->GetInterface(1)   -> power manage root
 *   *(void **)(root + 0x54)()                              -> impose (UI) root widget
 *   imposeRoot->FindChild(0x0EE0C8AF)                      -> the Quick Menu body box
 *
 * A caller (the bluetooth polling thread, which only starts once the shell is up) asks the shell
 * main thread to run quickmenu_row_poll() periodically; that is where every PAF call and every log
 * line happens. When the box exists and our row does not, the row is created and relinked in front of
 * the brightness slidebar; when the box is gone (menu closed) the cached pointer is dropped.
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
#include <paf/common/main_thread_call.h>
#include <psp2/kernel/clib.h>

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

typedef paf::ui::Widget* (*ImposeRootFn)();

paf::Plugin* ui_plugin = NULL;
paf::ui::Widget* row_widget = NULL;
paf::ui::Widget* row_box = NULL;
ImposeRootFn impose_root_fn = NULL;
bool language_ready = false;

/**
 * Mirror of PAF's internal child list node.
 *
 * `ui::Widget` keeps its children in `paf::list<ui::Widget*>`, a plain doubly linked list whose
 * iterator is a single node pointer (paf/std/ngp/list). PAF exposes no "insert at index" call, so the
 * row is relinked by hand. The layout is validated at runtime before touching anything.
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
 * Whether a widget is a slider-like control (the brightness slidebar is the only one above our row).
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

    // Unlink.
    node->prev->next = node->next;
    node->next->prev = node->prev;

    // Link in front of the target.
    node->prev = target->prev;
    node->next = target;
    target->prev->next = node;
    target->prev = node;

    return true;
}

/**
 * Resolve the impose root accessor once PAF is up.
 *
 * @return True when available.
 */
bool ensure_impose_root(void) {
    if (impose_root_fn != NULL) {
        return true;
    }

    paf::Plugin* power_manage = paf::Plugin::Find("power_manage_plugin");
    if (power_manage == NULL) {
        LOG_WARN("power_manage_plugin not found yet");
        return false;
    }

    void* power_root = power_manage->GetInterface(1);
    if (power_root == NULL) {
        LOG_WARN("power_manage_plugin has no interface 1");
        return false;
    }

    impose_root_fn =
        *reinterpret_cast<ImposeRootFn*>(reinterpret_cast<uintptr_t>(power_root) + POWER_ROOT_IMPOSE_ROOT_OFFSET);
    if (impose_root_fn == NULL) {
        LOG_ERROR("power manage root has no impose root accessor");
        return false;
    }

    LOG_INFO("Impose root accessor resolved");
    return true;
}

/**
 * Find the Quick Menu body box.
 *
 * @return Box widget, or NULL when the Quick Menu is not built right now.
 */
paf::ui::Widget* find_box(void) {
    if (!ensure_impose_root()) {
        return NULL;
    }

    paf::ui::Widget* root = impose_root_fn();
    if (root == NULL) {
        return NULL;
    }
    if (root->GetName().GetIDHash() == QUICK_MENU_BOX_ID) {
        return root;
    }

    return root->FindChild(paf::IDParam((uint32_t)QUICK_MENU_BOX_ID));
}

/**
 * Load our resource plugin if it is not loaded yet.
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

    paf::Plugin::LoadSync(init_param);
    ui_plugin = paf::Plugin::Find(UI_PLUGIN_NAME);
    if (ui_plugin == NULL) {
        LOG_ERROR("Failed to load %s", UI_RESOURCE_PATH);
        return false;
    }

    LOG_INFO("Loaded resource plugin %s", UI_RESOURCE_PATH);
    return true;
}

/**
 * Apply the current bluetooth state to the row labels.
 */
void refresh_row(void) {
    if (row_widget == NULL) {
        return;
    }

    if (!language_ready) {
        i18n_init();
        language_ready = true;
        LOG_INFO("System language index %d", i18n_current_index());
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
        // Dim the whole button while it must not react.
        button->SetColor(view_model.button_enabled ? paf::math::v4(1.0F, 1.0F, 1.0F, 1.0F)
                                                   : paf::math::v4(1.0F, 1.0F, 1.0F, 0.35F));
    }

    paf::ui::Widget* button_text = find_widget(row_widget, ID_BUTTON_TEXT);
    if (button_text != NULL && ui_render_button(&view_model, i18n_current_index(), buffer, LABEL_BUFFER) >= 0) {
        button_text->SetString(paf::wstring(buffer));
    }
}

/**
 * Button event handler: start the "connect every paired device" queue.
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
        LOG_DEBUG(0, "Button press ignored (bluetooth off, queue running, or nothing to connect)");
        return;
    }

    LOG_INFO("Button pressed, starting the connect queue");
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

    LOG_DEBUG(0, "Row destroyed, Quick Menu closed");
    row_widget = NULL;
}

/**
 * Attach the button behaviour to the row that was just created.
 *
 * @return True when the callbacks were registered.
 */
bool register_callbacks(void) {
    paf::ui::Widget* button = find_widget(row_widget, ID_BUTTON);
    if (button == NULL) {
        LOG_ERROR("Row has no button (%s)", ID_BUTTON);
        return false;
    }

    // The Quick Menu is touch driven; accept any of the equivalent "released/tapped" events. A second
    // event for the same tap is harmless: the queue ignores start requests while it is running.
    button->AddEventCallback(paf::ui::Handler::CB_TOUCH_RELEASE, on_button_event, NULL);
    button->AddEventCallback(paf::ui::Handler::CB_POINT_RELEASE, on_button_event, NULL);
    button->AddEventCallback(paf::ui::Handler::CB_GESTURE_TAP, on_button_event, NULL);

    row_widget->AddEventCallback(paf::ui::Handler::CB_STATE_TERM, on_row_terminated, NULL);
    return true;
}

/**
 * Create the row inside the Quick Menu box, before the brightness slidebar.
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
    LOG_DEBUG(0, "TemplateOpen(%s) returned 0x%08X", TEMPLATE_ROW, ret);

    row_widget = find_widget(box, ID_ROW);
    if (row_widget == NULL) {
        LOG_ERROR("Row widget was not created (missing %s in %s?)", ID_ROW, UI_RESOURCE_PATH);
        return false;
    }

    // Move the row in front of the brightness slidebar.
    paf::ui::Widget* slider = find_first_slider(box, 0);
    if (slider == NULL) {
        LOG_WARN("No slidebar found in the Quick Menu box, leaving the row at the bottom");
    } else {
        paf::ui::Widget* slider_top = find_top_level_ancestor(box, slider);
        LOG_DEBUG(0, "Brightness slidebar type=\"%s\", top-level=%p, row=%p", slider->GetTypeName(), (void*)slider_top,
                  (void*)row_widget);
        if (slider_top != NULL) {
            ChildNode* row_node = find_child_node(box, row_widget);
            ChildNode* slider_node = find_child_node(box, slider_top);
            if (row_node == NULL || slider_node == NULL || row_node->value != row_widget ||
                slider_node->value != slider_top) {
                LOG_ERROR("Child list layout mismatch (row_node=%p slider_node=%p), not reordering", (void*)row_node,
                          (void*)slider_node);
            } else if (!relink_before(row_node, slider_node)) {
                LOG_ERROR("Failed to relink the row in front of the slidebar");
            } else {
                LOG_INFO("Row inserted in front of the brightness slidebar");
                box->UpdateSize();
                row_widget->UpdateSize();
            }
        }
    }

#ifndef NDEBUG
    // Diagnostic: dump the box children so a wrong position can be diagnosed from the log.
    const int32_t children = box->GetChildrenNum();
    LOG_DEBUG(0, "Quick Menu box has %d children:", children);
    for (int32_t idx = 0; idx < children; idx++) {
        paf::ui::Widget* child = box->GetChild(idx);
        if (child == NULL) {
            continue;
        }
        LOG_DEBUG(0, "  [%d] type=\"%s\" id=0x%08X children=%d", idx, child->GetTypeName(),
                  (unsigned int)child->GetName().GetIDHash(), child->GetChildrenNum());
    }
#endif  // NDEBUG

    return register_callbacks();
}

/**
 * Main thread trampoline: make sure the row exists for the currently open Quick Menu and refresh it.
 *
 * @param userdata Unused.
 */
void poll_main_thread(void* userdata) {
    (void)userdata;

    paf::ui::Widget* box = find_box();
    if (box == NULL) {
        row_box = NULL;
        row_widget = NULL;
        return;
    }

    if (row_box != box || row_widget == NULL || find_widget(box, ID_ROW) == NULL) {
        row_box = box;
        row_widget = NULL;
        if (!ensure_plugin() || !create_row(box)) {
            return;
        }
        bt_state_mark_dirty();
    }

    if (bt_state_take_dirty()) {
        refresh_row();
    }
}

}  // namespace

extern "C" void quickmenu_row_request_poll(void) { new paf::common::MainThreadCall(NULL, poll_main_thread, NULL); }
