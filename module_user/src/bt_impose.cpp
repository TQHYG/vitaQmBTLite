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

namespace {

/** System separator plane, as created by PSVshellPlus inside the Quick Menu box. */
const uint32_t kSeparatorNameId = 0x7AC075F7U;
const uint32_t kSeparatorStyleId = 0x26C7781EU;
const float kSeparatorWidth = 835.0F;
const float kSeparatorHeight = 20.0F;

/** Resource ids, matching resource/vitaQmBTLite.xml. */
const char* const kTemplateId = "vqmbt_template";
const char* const kIdRowDevices = "vqmbt_row_devices";
const char* const kIdRowActions = "vqmbt_row_actions";
const char* const kIdTitle = "vqmbt_title";
const char* const kIdStatus = "vqmbt_status";
const char* const kIdButtonConnect = "vqmbt_btn_connect";
const char* const kIdButtonDisconnect = "vqmbt_btn_disconnect";
const char* const kIdBusy = "vqmbt_busy";

/** How often the block re-reads the kernel state (microseconds). */
const uint32_t kRefreshIntervalUs = 250 * 1000;

/** Buffer size for rendered labels (wide characters). */
const int kLabelBuffer = 128;

/**
 * Log helper that prefixes the layer marker.
 *
 * @param fmt Format string.
 * @param ... Format arguments.
 */
#define IMPOSE_LOG(fmt, ...) LOG_INFO("[impose] " fmt, ##__VA_ARGS__)

}  // namespace

BtImpose::BtImpose(paf::Plugin* plugin, paf::ui::Widget* box) : plugin_(plugin), box_(box) {
    if (plugin_ == NULL || box_ == NULL) {
        IMPOSE_LOG("constructed without a plugin or box");
        failed_ = true;
        return;
    }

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

    add_separator();

    i18n_init();
    if (title_ != NULL) {
        title_->SetString(paf::wstring(i18n_current(I18N_TITLE)));
    }
    if (busy_ != NULL) {
        busy_->Hide();
    }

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

    paf::ui::Widget* separator =
        impose->CreateWidget(box_, "plane", paf::IDParam(kSeparatorNameId), paf::IDParam(kSeparatorStyleId));
    if (separator == NULL) {
        IMPOSE_LOG("separator creation failed");
        return;
    }

    separator->SetSize(paf::math::v4(kSeparatorWidth, kSeparatorHeight, 0.0F, 0.0F));
    IMPOSE_LOG("separator created");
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

    wchar_t buffer[kLabelBuffer];
    if (status_ != NULL && ui_render_status(&view_model, i18n_current_index(), buffer, kLabelBuffer) >= 0) {
        status_->SetString(paf::wstring(buffer));
    }

    set_button_enabled(button_connect_, view_model.connect_enabled);
    set_button_enabled(button_disconnect_, view_model.disconnect_enabled);

    if (busy_ != NULL) {
        if (view_model.busy) {
            busy_->Show();
        } else {
            busy_->Hide();
        }
    }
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

    const uint32_t now = sceKernelGetProcessTimeLow();
    if (self->last_refresh_tick_ != 0 && (now - self->last_refresh_tick_) < kRefreshIntervalUs) {
        return;
    }
    self->last_refresh_tick_ = now;
    self->refresh();
}

}  // namespace vitaqmbt
