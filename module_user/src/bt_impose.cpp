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
 * @brief The bluetooth block injected into the PS Vita Quick Menu.
 *
 * Layout and materials follow GrapheneCt/PSVshellPlus, which puts a native block into the same Quick
 * Menu box: rows are `group`s of 728x70, icons are a `plane` with `anchor="1, 4"`, text uses
 * `align="1, 0" adjust="2, 2" anchor="1, 4"`, buttons use `_common_default_style_button`, and the
 * separator is created from the impose plugin.
 ******************************************************************************/

#include "bt_impose.h"

extern "C" {
#include "bt_state.h"
#include "i18n.h"
#include "log.h"
#include "ui_state.h"
#include "vqmbt.h"
}

#include <paf.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>

namespace vitaqmbt {

const uint32_t kQuickMenuBoxId = 0x0EE0C8AFU;

const char* const kIdRowDevices = "vqmbt_row_devices";

namespace {

/** System separator plane, as created by PSVshellPlus inside the Quick Menu box. */
const uint32_t kSeparatorNameId = 0x7AC075F7U;
const uint32_t kSeparatorStyleId = 0x26C7781EU;
const float kSeparatorWidth = 835.0F;
const float kSeparatorHeight = 20.0F;

/** Resource ids, matching resource/vitaQmBTLite.xml. */
const char* const kTemplateId = "vqmbt_template";
const char* const kIdRowActions = "vqmbt_row_actions";
const char* const kIdTitle = "vqmbt_title";
const char* const kIdStatus = "vqmbt_status";
const char* const kIdButtonConnect = "vqmbt_btn_connect";
const char* const kIdButtonDisconnect = "vqmbt_btn_disconnect";
const char* const kIdBusy = "vqmbt_busy";

/**
 * How often the block re-reads the kernel state when no event arrived (microseconds).
 *
 * Kernel events are drained on every frame, so this is only the safety net for a missed event.
 */
const uint32_t kRefreshIntervalUs = 100 * 1000;

/**
 * Log helper that prefixes the layer marker.
 *
 * @param fmt Format string.
 * @param ... Format arguments.
 */
#define IMPOSE_LOG(fmt, ...) LOG_INFO("[impose] " fmt, ##__VA_ARGS__)

/**
 * Debug-level variant, compiled out of release builds.
 *
 * @param fmt Format string.
 * @param ... Format arguments.
 */
#define IMPOSE_DEBUG(fmt, ...) LOG_DEBUG(0, "[impose] " fmt, ##__VA_ARGS__)

/**
 * Compare two NUL terminated wide strings without pulling in libc.
 *
 * @param lhs First string.
 * @param rhs Second string.
 * @return True when both are identical.
 */
bool wstr_equal(const wchar_t* lhs, const wchar_t* rhs) {
    while (*lhs != L'\0' && *lhs == *rhs) {
        lhs++;
        rhs++;
    }
    return *lhs == *rhs;
}

/**
 * Copy a NUL terminated wide string.
 *
 * @param destination Destination buffer.
 * @param source Source string.
 * @param capacity Destination capacity in wchar_t.
 */
void wstr_copy(wchar_t* destination, const wchar_t* source, int capacity) {
    int written = 0;
    while (source[written] != L'\0' && (written + 1) < capacity) {
        destination[written] = source[written];
        written++;
    }
    destination[written] = L'\0';
}

/**
 * Index of a widget among its parent's children, or -1.
 *
 * @param parent Container.
 * @param widget Widget to look for.
 * @return Index or -1.
 */
int32_t child_index(paf::ui::Widget* parent, paf::ui::Widget* widget) {
    if (parent == NULL || widget == NULL) {
        return -1;
    }
    const int32_t children = parent->GetChildrenNum();
    for (int32_t index = 0; index < children; index++) {
        if (parent->GetChild(index) == widget) {
            return index;
        }
    }
    return -1;
}

/**
 * Whether a widget's type name contains `needle`.
 *
 * @param widget Widget to test (may be NULL).
 * @param needle Lower case type name fragment.
 * @return True when the type name matches.
 */
bool type_contains(paf::ui::Widget* widget, const char* needle) {
    if (widget == NULL || needle == NULL) {
        return false;
    }
    const char* type = widget->GetTypeName();
    if (type == NULL) {
        return false;
    }
    for (const char* haystack = type; *haystack != '\0'; haystack++) {
        const char* h = haystack;
        const char* n = needle;
        while (*h != '\0' && *n != '\0' && *h == *n) {
            h++;
            n++;
        }
        if (*n == '\0') {
            return true;
        }
    }
    return false;
}

/**
 * First slider-like widget in a subtree, in child order (the brightness slidebar).
 *
 * @param parent Subtree to search.
 * @param depth Current recursion depth.
 * @return Slider widget or NULL.
 */
paf::ui::Widget* find_first_slider(paf::ui::Widget* parent, int depth) {
    if (parent == NULL || depth > 8) {
        return NULL;
    }
    const int32_t children = parent->GetChildrenNum();
    for (int32_t index = 0; index < children; index++) {
        paf::ui::Widget* child = parent->GetChild(index);
        if (child == NULL) {
            continue;
        }
        if (type_contains(child, "slidebar") || type_contains(child, "progressbar")) {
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
 * Direct child of `container` that owns `descendant` (or `descendant` itself).
 *
 * @param container Container whose children are examined.
 * @param descendant Widget to look for.
 * @param depth Current recursion depth.
 * @return Direct child of container, or NULL.
 */
paf::ui::Widget* top_level_child(paf::ui::Widget* container, paf::ui::Widget* descendant, int depth) {
    if (container == NULL || descendant == NULL || depth > 8) {
        return NULL;
    }
    const int32_t children = container->GetChildrenNum();
    for (int32_t index = 0; index < children; index++) {
        paf::ui::Widget* child = container->GetChild(index);
        if (child == descendant) {
            return child;
        }
        if (top_level_child(child, descendant, depth + 1) != NULL) {
            return child;
        }
    }
    return NULL;
}

/**
 * Move a widget so that it directly precedes `anchor` in its parent's child list.
 *
 * `Widget::SetParent(parent, sibling, flag)` is the documented way to reorder a child; the flag is
 * undocumented, so both values are tried and the result is verified by index.
 *
 * @param parent Container.
 * @param widget Widget to move.
 * @param anchor Sibling to end up in front of.
 * @return True when the widget ended up directly in front of the anchor.
 */
bool move_directly_before(paf::ui::Widget* parent, paf::ui::Widget* widget, paf::ui::Widget* anchor) {
    for (int32_t flag = 0; flag <= 1; flag++) {
        const int32_t result = widget->SetParent(parent, anchor, flag);
        const int32_t index = child_index(parent, widget);
        const int32_t anchor_index = child_index(parent, anchor);
        IMPOSE_DEBUG("SetParent(flag=%d) returned 0x%08X, index=%d anchor=%d", flag, result, index, anchor_index);
        if (index >= 0 && anchor_index >= 0 && index == (anchor_index - 1)) {
            return true;
        }
    }
    return false;
}

}  // namespace

BtImpose::BtImpose(paf::Plugin* plugin, paf::ui::Widget* box) : plugin_(plugin), box_(box) {
    if (plugin_ == NULL || box_ == NULL) {
        IMPOSE_LOG("constructed without a plugin or box");
        failed_ = true;
        return;
    }

    // The separator is created first so it is stacked in front of our rows: TemplateOpen() appends
    // the template's groups to the box, so creating it afterwards would leave it at the bottom.
    add_separator();

    // TemplateOpenParam's constructor is not exported by ScePaf; a zeroed instance is equivalent to
    // "no page event handlers", which is all we need.
    alignas(8) unsigned char template_param_storage[sizeof(paf::Plugin::TemplateOpenParam)] = {0};
    const paf::Plugin::TemplateOpenParam& template_param =
        *reinterpret_cast<const paf::Plugin::TemplateOpenParam*>(template_param_storage);

    int32_t ret = plugin_->TemplateOpen(box_, paf::IDParam(kTemplateId), template_param);
    IMPOSE_LOG("TemplateOpen returned 0x%08X", ret);

    row_devices_ = child(kIdRowDevices);
    row_actions_ = child(kIdRowActions);
    title_ = child(kIdTitle);
    status_ = child(kIdStatus);
    button_connect_ = child(kIdButtonConnect);
    button_disconnect_ = child(kIdButtonDisconnect);
    busy_ = child(kIdBusy);

    if (row_devices_ == NULL || row_actions_ == NULL || button_connect_ == NULL || button_disconnect_ == NULL) {
        IMPOSE_LOG("missing widgets (devices=%p actions=%p connect=%p disconnect=%p)", (void*)row_devices_,
                   (void*)row_actions_, (void*)button_connect_, (void*)button_disconnect_);
        failed_ = true;
        return;
    }

    // Native buttons use the decide event; that also covers pressing Cross while focused.
    button_connect_->AddEventCallback(paf::ui::ButtonBase::CB_BTN_DECIDE, &BtImpose::on_button, this);
    button_disconnect_->AddEventCallback(paf::ui::ButtonBase::CB_BTN_DECIDE, &BtImpose::on_button, this);

    i18n_init();
    if (title_ != NULL) {
        title_->SetString(paf::wstring(i18n_current(I18N_TITLE)));
    }
    if (button_connect_ != NULL) {
        button_connect_->SetString(paf::wstring(i18n_current(I18N_BUTTON_CONNECT_ALL)));
    }
    if (button_disconnect_ != NULL) {
        button_disconnect_->SetString(paf::wstring(i18n_current(I18N_BUTTON_DISCONNECT_ALL)));
    }
    if (busy_ != NULL) {
        busy_->Hide();
    }

    place_before_slider();

    IMPOSE_LOG("block created (language %d)", i18n_current_index());
    paf::common::MainThreadCallList::Register(&BtImpose::update, this);
    refresh();
}

BtImpose::~BtImpose() {
    IMPOSE_LOG("block destroyed");
    paf::common::MainThreadCallList::Unregister(&BtImpose::update, this);
}

paf::ui::Widget* BtImpose::child(const char* name) const {
    if (box_ == NULL || name == NULL) {
        return NULL;
    }
    return box_->FindChild(paf::IDParam(name));
}

void BtImpose::add_separator() {
    paf::Plugin* impose = paf::Plugin::Find("impose_plugin");
    if (impose == NULL) {
        IMPOSE_LOG("impose_plugin not found, no separator");
        return;
    }

    separator_ = impose->CreateWidget(box_, "plane", paf::IDParam(kSeparatorNameId), paf::IDParam(kSeparatorStyleId));
    if (separator_ == NULL) {
        IMPOSE_LOG("separator creation failed");
        return;
    }

    separator_->SetSize(paf::math::v4(kSeparatorWidth, kSeparatorHeight, 0.0F, 0.0F));
    IMPOSE_LOG("separator created (box child #%d)", child_index(box_, separator_));
}

void BtImpose::place_before_slider() {
    if (box_ == NULL) {
        return;
    }

    paf::ui::Widget* slider = find_first_slider(box_, 0);
    if (slider == NULL) {
        // No slidebar in the box: keep the natural order (separator, then our rows) at the bottom.
        IMPOSE_LOG("no slidebar in the quick menu box, leaving the block at the bottom");
        return;
    }

    paf::ui::Widget* anchor = top_level_child(box_, slider, 0);
    if (anchor == NULL) {
        IMPOSE_LOG("slidebar %p is not inside the box, leaving the block at the bottom", (void*)slider);
        return;
    }

    IMPOSE_LOG("brightness slidebar is box child #%d, block starts at #%d", child_index(box_, anchor),
               child_index(box_, row_devices_));

    // Reading order: each widget lands directly in front of the slidebar group, so the ones already
    // moved stay in front of it. Result: separator, devices row, actions row, then the slidebar.
    bool placed = true;
    if (separator_ != NULL) {
        placed = move_directly_before(box_, separator_, anchor);
    }
    if (placed) {
        placed = move_directly_before(box_, row_devices_, anchor);
    }
    if (placed) {
        placed = move_directly_before(box_, row_actions_, anchor);
    }
    if (!placed) {
        IMPOSE_LOG("could not move the block in front of the slidebar, leaving it where it is");
        return;
    }

    IMPOSE_LOG("block placed in front of the slidebar (devices #%d, actions #%d, separator #%d, slidebar #%d)",
               child_index(box_, row_devices_), child_index(box_, row_actions_), child_index(box_, separator_),
               child_index(box_, anchor));

#ifndef NDEBUG
    // The child order decides where the block shows up, so keep it in the log for field reports.
    const int32_t children = box_->GetChildrenNum();
    for (int32_t index = 0; index < children; index++) {
        paf::ui::Widget* entry = box_->GetChild(index);
        if (entry == NULL) {
            continue;
        }
        IMPOSE_LOG("  box child #%02d id=0x%08X type=%s", index, entry->GetName().GetIDHash(), entry->GetTypeName());
    }
#endif  // NDEBUG
}

void BtImpose::set_button_enabled(paf::ui::Widget* button, bool enabled) {
    if (button == NULL) {
        return;
    }

    paf::ui::ButtonBase* native = reinterpret_cast<paf::ui::ButtonBase*>(button);
    if (enabled) {
        native->Enable(true);  // Restores the system material and focus behaviour.
    } else {
        native->Disable(true);
    }
}

void BtImpose::refresh() {
    if (failed_ || box_ == NULL) {
        return;
    }

    BtRenderState state;
    if (!bt_state_query(&state)) {
        // Kernel module missing or unusable: show the bluetooth-off text and lock both actions.
        state.ui.bluetooth_on = false;
        state.ui.connected_count = 0;
        state.ui.paired_count = 0;
        state.ui.queue_kind = UI_QUEUE_NONE;
        state.ui.first_connected_name = NULL;
    }

    UiViewModel view_model;
    ui_compute(&state.ui, &view_model);

    // Only touch a widget when what it shows actually changed: every SetString()/Enable()/Disable()
    // costs a re-layout in the Quick Menu, which is what made the previous build stutter.
    wchar_t buffer[kLabelBufferSize];
    if (status_ != NULL && ui_render_status(&view_model, i18n_current_index(), buffer, kLabelBufferSize) >= 0) {
        if (!applied_valid_ || !wstr_equal(applied_status_, buffer)) {
            status_->SetString(paf::wstring(buffer));
            wstr_copy(applied_status_, buffer, kLabelBufferSize);
            IMPOSE_LOG("status changed: text=%d name=\"%s\"", (int)view_model.status_text,
                       view_model.name != NULL ? view_model.name : "");
        }
    }

    if (!applied_valid_ || applied_connect_ != view_model.connect_enabled) {
        set_button_enabled(button_connect_, view_model.connect_enabled);
        applied_connect_ = view_model.connect_enabled;
    }
    if (!applied_valid_ || applied_disconnect_ != view_model.disconnect_enabled) {
        set_button_enabled(button_disconnect_, view_model.disconnect_enabled);
        applied_disconnect_ = view_model.disconnect_enabled;
    }

    if (busy_ != NULL && (!applied_valid_ || applied_busy_ != view_model.busy)) {
        if (view_model.busy) {
            busy_->Show();
        } else {
            busy_->Hide();
        }
        applied_busy_ = view_model.busy;
    }

    applied_valid_ = true;
}

void BtImpose::on_button(int32_t type, paf::ui::Handler* self, paf::ui::Event* event, void* userdata) {
    (void)type;
    (void)event;

    BtImpose* obj = reinterpret_cast<BtImpose*>(userdata);
    paf::ui::Widget* widget = reinterpret_cast<paf::ui::Widget*>(self);
    if (obj == NULL || widget == NULL) {
        return;
    }

    const uint32_t id = widget->GetName().GetIDHash();
    int ret = VQMBT_ERROR_INVALID_ARGUMENT;
    if (id == paf::IDParam(kIdButtonConnect).GetIDHash()) {
        ret = kvqmbt_queue_start(VQMBT_QUEUE_MODE_CONNECT);
        IMPOSE_LOG("connect-all requested, kvqmbt_queue_start returned 0x%08X", ret);
    } else if (id == paf::IDParam(kIdButtonDisconnect).GetIDHash()) {
        ret = kvqmbt_queue_start(VQMBT_QUEUE_MODE_DISCONNECT);
        IMPOSE_LOG("disconnect-all requested, kvqmbt_queue_start returned 0x%08X", ret);
    } else {
        return;
    }

    // Reflect the new state immediately instead of waiting for the next refresh tick.
    obj->dirty_ = true;
    obj->refresh();
}

void BtImpose::update(void* arg) {
    BtImpose* self = reinterpret_cast<BtImpose*>(arg);
    if (self == NULL) {
        return;
    }

    // The Quick Menu was closed: our widgets are gone with it, so let go of everything.
    paf::Plugin* power_manage = paf::Plugin::Find("power_manage_plugin");
    void* power_root = (power_manage != NULL) ? power_manage->GetInterface(1) : NULL;
    if (power_root == NULL) {
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory) the block owns itself, like PSVshellPlus'
        delete self;
        return;
    }

    paf::ui::Widget* (*get_impose_root)() =
        *reinterpret_cast<paf::ui::Widget* (*)()>(reinterpret_cast<uintptr_t>(power_root) + 0x54);
    paf::ui::Widget* impose_root = (get_impose_root != NULL) ? get_impose_root() : NULL;
    if (impose_root == NULL || impose_root->FindChild(paf::IDParam(kQuickMenuBoxId)) == NULL) {
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory) the block owns itself, like PSVshellPlus'
        delete self;
        return;
    }

    // The kernel queues an event for every bluetooth state change, so draining it reacts within one
    // frame instead of at the next poll. The poll itself is the safety net for a missed event.
    VqmbtEvent event;
    for (int drained = 0; drained < 32; drained++) {
        if (kvqmbt_read_event(&event, 1) != 1) {
            break;
        }
        self->dirty_ = true;
    }

    const uint32_t now = sceKernelGetProcessTimeLow();
    if (!self->dirty_ && self->last_refresh_tick_ != 0 && (now - self->last_refresh_tick_) < kRefreshIntervalUs) {
        return;
    }
    self->last_refresh_tick_ = now;
    self->dirty_ = false;
    self->refresh();
}

}  // namespace vitaqmbt
