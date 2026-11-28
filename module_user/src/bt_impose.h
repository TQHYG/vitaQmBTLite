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

namespace vitaqmbt {

/** Quick Menu body box. Everything in the menu is stacked inside it. */
extern const uint32_t kQuickMenuBoxId;

class BtImpose {
   public:
    /**
     * Build the block inside the Quick Menu box.
     *
     * @param plugin Our loaded resource plugin.
     * @param box Quick Menu body box.
     */
    BtImpose(paf::Plugin* plugin, paf::ui::Widget* box);

    ~BtImpose();

    BtImpose(const BtImpose&) = delete;
    BtImpose& operator=(const BtImpose&) = delete;
    BtImpose(BtImpose&&) = delete;
    BtImpose& operator=(BtImpose&&) = delete;

    /**
     * Main thread update: refresh the labels and drop the object once the menu is gone.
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

   private:
    void refresh();

    /**
     * Find one of our widgets.
     *
     * @param name Resource id.
     * @return Widget or NULL.
     */
    paf::ui::Widget* child(const char* name) const;

    /**
     * Add the native separator line below the block.
     */
    void add_separator();

    /**
     * Enable or disable a button, logging the first failure only.
     *
     * @param button Button widget (may be NULL).
     * @param enabled Desired state.
     */
    static void set_button_enabled(paf::ui::Widget* button, bool enabled);

    paf::Plugin* plugin_ = NULL;
    paf::ui::Widget* box_ = NULL;
    paf::ui::Widget* row_devices_ = NULL;
    paf::ui::Widget* row_actions_ = NULL;
    paf::ui::Widget* title_ = NULL;
    paf::ui::Widget* status_ = NULL;
    paf::ui::Widget* button_connect_ = NULL;
    paf::ui::Widget* button_disconnect_ = NULL;
    paf::ui::Widget* busy_ = NULL;
    uint32_t last_refresh_tick_ = 0;
    bool failed_ = false;
};

}  // namespace vitaqmbt

#endif  // BT_IMPOSE_H
