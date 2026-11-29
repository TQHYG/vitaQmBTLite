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
 * Modelled on PSVshellPlus' `Impose` class: one object owns the widgets it added, refreshes itself
 * from a single main-thread update callback, and deletes itself as soon as the Quick Menu goes away.
 ******************************************************************************/

#ifndef BT_IMPOSE_H
#define BT_IMPOSE_H

#include <paf.h>
#include <stdint.h>
#include <wchar.h>

struct BtRenderState;

namespace vitaqmbt {

/** Quick Menu body box. Everything in the menu is stacked inside it. */
extern const uint32_t kQuickMenuBoxId;

/**
 * Resource id of the block's first row (`vqmbt_row_devices`).
 *
 * Exposed so the injection task can tell whether the block is already in the box.
 */
extern const char* const kIdRowDevices;

class BtImpose {
   public:
    /**
     * Build the block inside the Quick Menu box.
     *
     * @param plugin Our loaded resource plugin.
     * @param impose_root Impose root widget (used to detect when the Quick Menu closes).
     * @param box Quick Menu body box.
     */
    BtImpose(paf::Plugin* plugin, paf::ui::Widget* impose_root, paf::ui::Widget* box);

    ~BtImpose();

    BtImpose(const BtImpose&) = delete;
    BtImpose& operator=(const BtImpose&) = delete;
    BtImpose(BtImpose&&) = delete;
    BtImpose& operator=(BtImpose&&) = delete;

    /**
     * Whether construction failed (missing plugin/box/widgets). The caller then deletes the object.
     *
     * @return True when the block is unusable.
     */
    bool failed() const { return failed_; }

    /**
     * Main thread update: drain kernel events, apply worker snapshots, and drop the object once
     * the Quick Menu closes.
     *
     * @param arg The BtImpose instance.
     */
    static void update(void* arg);

    /**
     * Button handler shared by both actions.
     *
     * @param type Event type.
     * @param self Widget that received the event.
     * @param event Event details.
     * @param userdata The BtImpose instance.
     */
    static void on_button(int32_t type, paf::ui::Handler* self, paf::ui::Event* event, void* userdata);

    /** Render buffer size, in wchar_t. */
    static const int kLabelBufferSize = 128;

   private:
    /**
     * Push a rendered bluetooth snapshot into PAF widgets, touching only values that changed.
     *
     * @param state Snapshot to display.
     */
    void apply_snapshot(const BtRenderState* state);

    /**
     * Synchronous fallback refresh used only if the background worker thread could not start.
     */
    void refresh_sync();

    /**
     * Find one of our widgets.
     *
     * @param name Resource id.
     * @return Widget or NULL.
     */
    paf::ui::Widget* child(const char* name) const;

    /**
     * Create one native Quick Menu separator plane inside the box.
     *
     * @return Created separator widget, or NULL on failure.
     */
    paf::ui::Widget* create_separator() const;

    /**
     * Create an upper separator ahead of our template only when the Quick Menu does not already
     * have one in that slot.
     *
     * @param anchor Direct child of `box_` holding the brightness slidebar, or NULL when appending
     *               at the bottom.
     */
    void prepare_upper_separator(paf::ui::Widget* anchor);

    /**
     * Destroy any separators we created if template instantiation failed partway through.
     */
    void destroy_separators();

    /**
     * Queue PAF's deferred sibling reorder so our block sits between the network buttons and the
     * brightness slidebar, with one separator above (reusing the network row's trailing separator
     * when present) and one separator below.
     *
     * @param anchor Direct child of `box_` holding the brightness slidebar.
     */
    void queue_placement_before(paf::ui::Widget* anchor);

    /**
     * Enable or disable a native button immediately.
     *
     * @param button Button widget (may be NULL).
     * @param enabled Desired state.
     */
    static void set_button_enabled(paf::ui::Widget* button, bool enabled);

    paf::Plugin* plugin_ = NULL;
    paf::ui::Widget* impose_root_ = NULL;
    paf::ui::Widget* box_ = NULL;
    paf::ui::Widget* row_devices_ = NULL;
    paf::ui::Widget* row_actions_ = NULL;
    paf::ui::Widget* title_ = NULL;
    paf::ui::Widget* status_ = NULL;
    paf::ui::Widget* button_connect_ = NULL;
    paf::ui::Widget* button_disconnect_ = NULL;
    paf::ui::Widget* busy_ = NULL;
    paf::ui::Widget* top_separator_ = NULL;
    paf::ui::Widget* separator_ = NULL;

    // Last state pushed into the widgets. PAF re-lays out a text or a button on every SetString()/
    // Enable()/Disable(), so only real transitions touch widgets.
    wchar_t applied_status_[kLabelBufferSize] = {0};
    bool applied_connect_ = false;
    bool applied_disconnect_ = false;
    bool applied_busy_ = false;
    bool applied_valid_ = false;

    uint32_t last_poll_tick_ = 0;
    uint32_t last_applied_seq_ = 0;
    uint32_t min_action_gen_ = 0;
    bool worker_active_ = false;
#ifndef NDEBUG
    uint8_t layout_log_frames_ = 0;
#endif  // NDEBUG
    bool failed_ = false;
};

}  // namespace vitaqmbt

#endif  // BT_IMPOSE_H
