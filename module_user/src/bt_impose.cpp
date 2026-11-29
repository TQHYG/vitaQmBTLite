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
 * Layout and materials follow Sony's impose_plugin.xml and GrapheneCt/PSVshellPlus: rows are
 * `group`s of 728x70, icons are an 80x80 `plane` anchored with `anchor="1, 4" pos="0, 0"`, titles
 * align at `pos="44, 0"`, buttons use `_common_default_style_button`, and separators come from
 * `impose_plugin`.
 *
 * Placement between the network toggle buttons and the brightness slidebar:
 *   Sony's Quick Menu puts a trailing separator (`0xB97D057C`, a `plane` of 835x20) at the bottom
 *   of the network block (`0x950BFA5A`), directly ahead of the brightness group (`0xE792FA65`).
 *   We therefore reuse that upper separator when present, create our own lower separator after our
 *   two rows, and queue PAF's deferred `Widget::SetBehind(brightness_group)` in reading order:
 *   row_devices -> row_actions -> separator -> brightness_group.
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

/** System separator plane, as created by PSVshellPlus and Sony's impose_plugin.xml. */
const uint32_t kSeparatorNameId = 0x7AC075F7U;
const uint32_t kSeparatorStyleId = 0x26C7781EU;
const float kSeparatorWidth = 835.0F;
const float kSeparatorHeight = 20.0F;

/** System brightness row and slidebar ids from Sony's impose_plugin.xml (template 0xABC42164). */
const uint32_t kBrightnessGroupId = 0xE792FA65U;
const uint32_t kBrightnessSlidebarId = 0xC3CCAD62U;

/** Resource ids, matching resource/vitaQmBTLite.xml. */
const char* const kTemplateId = "vqmbt_template";
const char* const kIdRowActions = "vqmbt_row_actions";
const char* const kIdTitle = "vqmbt_title";
const char* const kIdStatus = "vqmbt_status";
const char* const kIdButtonConnect = "vqmbt_btn_connect";
const char* const kIdButtonDisconnect = "vqmbt_btn_disconnect";
const char* const kIdBusy = "vqmbt_busy";

/**
 * Safety-net refresh cadence (microseconds) when no kernel event arrived.
 *
 * Kernel events wake the background worker on the exact frame they arrive, so this timer only
 * catches missed or deferred state transitions without touching the shell main thread.
 */
const uint32_t kRefreshIntervalUs = 250U * 1000U;

/**
 * Log helper that prefixes the layer marker.
 *
 * @param fmt Format string.
 * @param ... Format arguments.
 */
#define IMPOSE_LOG(fmt, ...) LOG_INFO("[impose] " fmt, ##__VA_ARGS__)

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
 * Whether a direct child of the Quick Menu box is a separator plane.
 *
 * In Sony's impose_plugin.xml, content sections in box `0x0EE0C8AF` are `group` widgets while
 * every top-level `plane` child is a ruled separator line (835x20).
 *
 * @param widget Direct child of the Quick Menu box (may be NULL).
 * @return True when it is a separator plane.
 */
bool is_separator_widget(paf::ui::Widget* widget) { return type_contains(widget, "plane"); }

/**
 * First slider-like widget in a subtree, in child order (fallback when known brightness ids miss).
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
 * Find the direct child of `box` representing the brightness slidebar section.
 *
 * Checks Sony's exact brightness group and slidebar ids first, then falls back to the first
 * slidebar in child order. Returns NULL on models without a brightness slider (e.g. PS TV).
 *
 * @param box Quick Menu body box.
 * @return Direct child of `box` to insert before, or NULL.
 */
paf::ui::Widget* find_brightness_anchor(paf::ui::Widget* box) {
    if (box == NULL) {
        return NULL;
    }

    paf::ui::Widget* target = box->FindChild(paf::IDParam(kBrightnessGroupId));
    if (target == NULL) {
        target = box->FindChild(paf::IDParam(kBrightnessSlidebarId));
    }
    if (target == NULL) {
        target = find_first_slider(box, 0);
    }
    if (target == NULL) {
        return NULL;
    }

    return top_level_child(box, target, 0);
}

#ifndef NDEBUG
/**
 * Dump direct children of the Quick Menu box once PAF's UpdateRestruct() has settled.
 *
 * @param box Quick Menu body box.
 */
void log_settled_box(paf::ui::Widget* box) {
    const int32_t children = box->GetChildrenNum();
    IMPOSE_LOG("settled quick menu box (%d children):", children);
    for (int32_t index = 0; index < children; index++) {
        paf::ui::Widget* entry = box->GetChild(index);
        if (entry == NULL) {
            continue;
        }
        IMPOSE_LOG("  box child #%02d id=0x%08X type=%s", index, entry->GetName().GetIDHash(), entry->GetTypeName());
    }
}
#endif  // NDEBUG

}  // namespace

BtImpose::BtImpose(paf::Plugin* plugin, paf::ui::Widget* impose_root, paf::ui::Widget* box)
    : plugin_(plugin), impose_root_(impose_root), box_(box) {
    if (plugin_ == NULL || impose_root_ == NULL || box_ == NULL) {
        IMPOSE_LOG("constructed without a plugin, impose root, or box");
        failed_ = true;
        return;
    }

    paf::ui::Widget* anchor = find_brightness_anchor(box_);
    prepare_upper_separator(anchor);

    paf::Plugin::TemplateOpenParam template_param;
    const int32_t ret = plugin_->TemplateOpen(box_, paf::IDParam(kTemplateId), template_param);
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
        destroy_separators();
        failed_ = true;
        return;
    }

    if (anchor != NULL) {
        separator_ = create_separator();
        queue_placement_before(anchor);
    } else {
        IMPOSE_LOG("no brightness slidebar found, keeping block at the bottom");
    }

    // Native buttons use the decide event; that also covers pressing Cross while focused.
    button_connect_->AddEventCallback(paf::ui::ButtonBase::CB_BTN_DECIDE, &BtImpose::on_button, this);
    button_disconnect_->AddEventCallback(paf::ui::ButtonBase::CB_BTN_DECIDE, &BtImpose::on_button, this);

    i18n_init();
    if (title_ != NULL) {
        title_->SetString(paf::wstring(i18n_current(I18N_TITLE)));
    }
    button_connect_->SetString(paf::wstring(i18n_current(I18N_BUTTON_CONNECT_ALL)));
    button_disconnect_->SetString(paf::wstring(i18n_current(I18N_BUTTON_DISCONNECT_ALL)));

    // Drop stale kernel events accumulated while the Quick Menu was closed.
    (void)kvqmbt_read_event(NULL, 0);

    // Lazily start the background worker on first menu open so SceBt calls never block SceShell.
    worker_active_ = bt_state_worker_start();
    if (worker_active_) {
        BtRenderState cached;
        uint32_t seq = 0;
        if (bt_state_try_get(&cached, &seq, 0U)) {
            apply_snapshot(&cached);
            last_applied_seq_ = seq;
        }
        bt_state_request_refresh();
    } else {
        IMPOSE_LOG("background worker unavailable, falling back to synchronous queries");
        refresh_sync();
    }

    last_poll_tick_ = sceKernelGetProcessTimeLow();
    IMPOSE_LOG("block created (language %d, worker=%d)", i18n_current_index(), (int)worker_active_);
    paf::common::MainThreadCallList::Register(&BtImpose::update, this);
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

paf::ui::Widget* BtImpose::create_separator() const {
    paf::Plugin* impose = paf::Plugin::Find("impose_plugin");
    if (impose == NULL) {
        IMPOSE_LOG("impose_plugin not found, no separator");
        return NULL;
    }

    paf::ui::Widget* sep =
        impose->CreateWidget(box_, "plane", paf::IDParam(kSeparatorNameId), paf::IDParam(kSeparatorStyleId));
    if (sep == NULL) {
        IMPOSE_LOG("separator creation failed");
        return NULL;
    }

    sep->SetSize(paf::math::v4(kSeparatorWidth, kSeparatorHeight, 0.0F, 0.0F));
    return sep;
}

void BtImpose::prepare_upper_separator(paf::ui::Widget* anchor) {
    // When inserting ahead of the brightness row, the network block above it already ends with its
    // own trailing separator (0xB97D057C), so only add an upper separator if that slot lacks one.
    // When appending at the bottom (no brightness row, e.g. PS TV), the last system row has no
    // trailing separator, so create one before opening our template.
    if (anchor != NULL) {
        const int32_t anchor_idx = child_index(box_, anchor);
        paf::ui::Widget* prev = (anchor_idx > 0) ? box_->GetChild(anchor_idx - 1) : NULL;
        if (anchor_idx > 0 && !is_separator_widget(prev)) {
            top_separator_ = create_separator();
        }
        return;
    }

    const int32_t count = box_->GetChildrenNum();
    paf::ui::Widget* last = (count > 0) ? box_->GetChild(count - 1) : NULL;
    if (count > 0 && !is_separator_widget(last)) {
        separator_ = create_separator();
    }
}

void BtImpose::destroy_separators() {
    if (top_separator_ != NULL) {
        top_separator_->DestroyWidget();
        top_separator_ = NULL;
    }
    if (separator_ != NULL) {
        separator_->DestroyWidget();
        separator_ = NULL;
    }
}

void BtImpose::queue_placement_before(paf::ui::Widget* anchor) {
    if (box_ == NULL || anchor == NULL) {
        return;
    }

    // Widget::SetBehind(anchor) queues a deferred RestructInfo processed in FIFO order by
    // Widget::UpdateRestruct() on this same frame, inserting each widget immediately before
    // `anchor` in box_->m_children and marking box_'s vertical layouter dirty.
    // Order: [optional top_separator_] -> row_devices_ -> row_actions_ -> separator_ -> anchor.
    int32_t ret_top = 0;
    if (top_separator_ != NULL) {
        ret_top = top_separator_->SetBehind(anchor);
    }
    const int32_t ret_dev = row_devices_->SetBehind(anchor);
    const int32_t ret_act = row_actions_->SetBehind(anchor);
    const int32_t ret_sep = (separator_ != NULL) ? separator_->SetBehind(anchor) : 0;

    IMPOSE_LOG("queued placement before brightness #%d (top=0x%08X dev=0x%08X act=0x%08X sep=0x%08X)",
               child_index(box_, anchor), ret_top, ret_dev, ret_act, ret_sep);
}

void BtImpose::set_button_enabled(paf::ui::Widget* button, bool enabled) {
    if (button == NULL) {
        return;
    }

    paf::ui::ButtonBase* native = reinterpret_cast<paf::ui::ButtonBase*>(button);
    if (enabled) {
        native->Enable(true);  // Immediate state transition with native system chrome.
    } else {
        native->Disable(true);
    }
}

void BtImpose::apply_snapshot(const BtRenderState* state) {
    if (failed_ || box_ == NULL || state == NULL) {
        return;
    }

    UiViewModel view_model;
    ui_compute(&state->ui, &view_model);

    // Only touch a widget when what it shows actually changed: every SetString()/Enable()/Disable()
    // triggers a PAF re-layout.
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

    if (busy_ != NULL) {
        paf::ui::BusyIndicator* spinner = reinterpret_cast<paf::ui::BusyIndicator*>(busy_);
        if (view_model.busy && (!applied_valid_ || !applied_busy_)) {
            spinner->Start();
            applied_busy_ = true;
        } else if (!view_model.busy && applied_valid_ && applied_busy_) {
            spinner->Stop();
            applied_busy_ = false;
        } else if (!applied_valid_) {
            applied_busy_ = false;
        }
    }

    applied_valid_ = true;
}

void BtImpose::refresh_sync() {
    BtRenderState state;
    if (!bt_state_query(&state)) {
        sceClibMemset(&state, 0, sizeof(state));
        state.ui.bluetooth_on = false;
        state.ui.queue_kind = UI_QUEUE_NONE;
    }
    apply_snapshot(&state);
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
    VqmbtQueueMode mode = VQMBT_QUEUE_MODE_CONNECT;
    if (id == paf::IDParam(kIdButtonConnect).GetIDHash()) {
        mode = VQMBT_QUEUE_MODE_CONNECT;
        IMPOSE_LOG("connect-all clicked");
    } else if (id == paf::IDParam(kIdButtonDisconnect).GetIDHash()) {
        mode = VQMBT_QUEUE_MODE_DISCONNECT;
        IMPOSE_LOG("disconnect-all clicked");
    } else {
        return;
    }

    // Update the UI optimistically on this very frame (zero kernel syscalls on the UI thread),
    // then hand the queue start to the background worker. If the kernel rejects or immediately
    // finishes the run, the worker's post-action snapshot supersedes this state on the next frame.
    BtRenderState optimistic;
    sceClibMemset(&optimistic, 0, sizeof(optimistic));
    optimistic.ui.bluetooth_on = true;
    optimistic.ui.queue_kind = (mode == VQMBT_QUEUE_MODE_DISCONNECT) ? UI_QUEUE_DISCONNECT : UI_QUEUE_CONNECT;
    obj->apply_snapshot(&optimistic);

    if (obj->worker_active_) {
        obj->min_action_gen_ = bt_state_request_action(mode);
        obj->last_applied_seq_ = 0U;
    } else {
        const int ret = kvqmbt_queue_start(mode);
        IMPOSE_LOG("kvqmbt_queue_start(mode=%d) returned 0x%08X", (int)mode, ret);
        obj->refresh_sync();
    }
}

void BtImpose::update(void* arg) {
    BtImpose* self = reinterpret_cast<BtImpose*>(arg);
    if (self == NULL) {
        return;
    }

    // The Quick Menu was closed: our widgets are gone with it, so let go of everything.
    if (self->impose_root_ == NULL || self->impose_root_->FindChild(paf::IDParam(kQuickMenuBoxId)) == NULL) {
        // NOLINTNEXTLINE(cppcoreguidelines-owning-memory) the block owns itself, like PSVshellPlus'
        delete self;
        return;
    }

#ifndef NDEBUG
    // Log the settled child order on the second update frame, after PAF's UpdateRestruct() has
    // applied the deferred SetBehind() moves queued during construction.
    if (self->layout_log_frames_ < 2U && self->box_ != NULL) {
        self->layout_log_frames_++;
        if (self->layout_log_frames_ == 2U) {
            log_settled_box(self->box_);
        }
    }
#endif  // NDEBUG

    // Drain the lock-free kernel event ring buffer on every frame so BT toggles, connections,
    // disconnections, and queue completion wake the background worker immediately.
    bool event_seen = false;
    VqmbtEvent event;
    for (int drained = 0; drained < 32; drained++) {
        const int ret = kvqmbt_read_event(&event, 1);
        if (ret == 1) {
            event_seen = true;
            continue;
        }
        if (ret == VQMBT_ERROR_CB_OVERFLOW) {
            event_seen = true;
        }
        break;
    }

    const uint32_t now = sceKernelGetProcessTimeLow();
    const bool poll_due = (self->last_poll_tick_ == 0U || (now - self->last_poll_tick_) >= kRefreshIntervalUs);

    if (self->worker_active_) {
        if (event_seen || poll_due) {
            self->last_poll_tick_ = now;
            bt_state_request_refresh();
        }

        BtRenderState latest;
        uint32_t seq = 0;
        if (bt_state_try_get(&latest, &seq, self->min_action_gen_) && seq != self->last_applied_seq_) {
            self->last_applied_seq_ = seq;
            self->apply_snapshot(&latest);
        }
    } else if (event_seen || poll_due) {
        self->last_poll_tick_ = now;
        self->refresh_sync();
    }
}

}  // namespace vitaqmbt
