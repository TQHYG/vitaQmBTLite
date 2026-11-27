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
 * Layout goal: one row between the three quick setting tiles (airplane mode, Wi-Fi, Bluetooth) and
 * the brightness slidebar.
 *
 * The Quick Menu body is a vertically auto-laid-out `ui::Box` (id 0x0EE0C8AF): its children are
 * stacked in list order, so getting the row in the right place is a matter of putting it at the
 * right position in the box's child list. PAF has no "insert child at index" call, so the row is
 * created last (appended) and then relinked in front of the brightness slidebar.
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

/** Resource plugin name and file. Kept next to the plugins for easy management. */
static const char* const UI_PLUGIN_NAME = "vitaQmBTLite_ui";
static const char* const UI_RESOURCE_PATH = "ur0:tai/vitaQmBTLite.rco";

/** Widget/template ids from resource/vitaQmBTLite.xml. */
static const char* const TEMPLATE_ROW = "vqmbt_row_template";
static const char* const ID_ROW = "vqmbt_row";
static const char* const ID_TITLE = "vqmbt_title";
static const char* const ID_STATUS = "vqmbt_status";
static const char* const ID_BUTTON = "vqmbt_button";
static const char* const ID_BUTTON_TEXT = "vqmbt_button_text";

/** Buffer size for rendered labels (wide characters). */
#define LABEL_BUFFER 128

/** Row height used when the resource leaves it unset. */
#define ROW_HEIGHT_FALLBACK 64.0f

namespace {

paf::Plugin* ui_plugin = NULL;       // Our resource plugin, once loaded.
paf::ui::Widget* row_widget = NULL;  // Row inside the currently open Quick Menu, NULL when closed.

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

    static const char* const needles[] = {"slidebar", "progressbar"};
    for (const char* needle : needles) {
        const char* haystack = type;
        while (*haystack != '\0') {
            const char* h = haystack;
            const char* n = needle;
            while (*h != '\0' && *n != '\0' && *h == *n) {
                h++;
                n++;
            }
            if (*n == '\0') {
                return true;
            }
            haystack++;
        }
    }

    return false;
}

/**
 * Depth first search for the first slider-like widget, in child order.
 *
 * Child order matters: the brightness slidebar is created before the music row, so the first slider
 * found is the brightness one.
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
 * Mirror of PAF's internal child list node.
 *
 * `ui::Widget` keeps its children in `paf::list<ui::Widget*>`, a plain doubly linked list whose
 * iterator is a single node pointer (see paf/std/ngp/list). PAF exposes no "insert at index" call,
 * so the row is relinked by hand. The layout is validated at runtime before we touch anything.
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

    return true;
}

/**
 * Apply the current bluetooth state to the row labels.
 */
void refresh_row() {
    if (row_widget == NULL) {
        return;
    }

    BtRenderState state;
    sceClibMemset(&state, 0, sizeof(state));
    bt_state_read(&state);

    UiViewModel view_model;
    ui_compute(&state.ui, &view_model);

    wchar_t buffer[LABEL_BUFFER];

    if (ui_render_status(&view_model, i18n_current_index(), buffer, LABEL_BUFFER) >= 0) {
        paf::ui::Widget* status = find_widget(row_widget, ID_STATUS);
        if (status != NULL) {
            status->SetString(paf::wstring(buffer));
        }
    }

    paf::ui::Widget* title = find_widget(row_widget, ID_TITLE);
    if (title != NULL) {
        title->SetString(paf::wstring(i18n_current(I18N_TITLE)));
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
 * Main thread trampoline used to marshal refreshes coming from the kernel event thread.
 *
 * @param userdata Unused.
 */
void refresh_main_thread(void* userdata) {
    (void)userdata;
    refresh_row();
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
    sceClibMemset(&state, 0, sizeof(state));
    bt_state_read(&state);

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

    // The queue events will drive the label updates, but refresh once now for immediate feedback.
    bt_state_refresh();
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
 * Load our resource plugin if it is not loaded yet.
 *
 * @return True when the plugin is usable.
 */
bool ensure_plugin() {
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
 * Attach the button behaviour to the row that was just created.
 *
 * @return True when the callbacks were registered.
 */
bool register_callbacks() {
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

}  // namespace

void quickmenu_row_on_quick_menu_ready(void* parent_widget) {
    if (parent_widget == NULL) {
        LOG_ERROR("quick_menu_init gave us no widget");
        return;
    }

    paf::ui::Widget* root = (paf::ui::Widget*)parent_widget;

    paf::ui::Widget* box = NULL;
    if (root->GetName().GetIDHash() == QUICK_MENU_BOX_ID) {
        box = root;
    } else {
        box = root->FindChild(paf::IDParam((uint32_t)QUICK_MENU_BOX_ID));
    }
    if (box == NULL) {
        LOG_ERROR("Could not find the Quick Menu box (0x%08X)", QUICK_MENU_BOX_ID);
        return;
    }

    if (find_widget(box, ID_ROW) != NULL) {
        // Already inserted for this Quick Menu instance.
        row_widget = find_widget(box, ID_ROW);
        refresh_row();
        return;
    }

    if (!ensure_plugin()) {
        return;
    }

    if (!create_row(box)) {
        row_widget = NULL;
        return;
    }

    if (!register_callbacks()) {
        return;
    }

    refresh_row();
    LOG_INFO("Bluetooth row ready");
}

void quickmenu_row_request_refresh(void) {
    if (row_widget == NULL) {
        return;
    }
    new paf::common::MainThreadCall(NULL, refresh_main_thread, NULL);
}
