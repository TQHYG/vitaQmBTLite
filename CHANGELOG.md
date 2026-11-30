# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [3.0.3] - 2026-11-30

Refines the Quick Menu Bluetooth icon's stroke thickness, proportions, satin-silver base tone, and
restrained top-edge bevel highlights to match Sony's built-in Quick Menu icons (Brightness, Master
Volume, and Music) more closely.

### Changed

- **Quick Menu Bluetooth icon (`tools/make_bt_icon.py`, `module_user/resource/texture/bt.png`,
  `module_user/resource/vitaQmBTLite.rco`)**:
  - Widened stroke thickness from `3.5 px` to `4.45 px` and adjusted height (`43 px`), arrow slope
    ratio (`1.24`), and tail reach (`11.5 px`) to match the visual weight of the native Volume and
    Music icons while keeping the interior cutouts open and crisp.
  - Lowered the flat bright white body to a satin-silver base matching the native icons (~188
    composited luminance on the dark Quick Menu background), added subtle SDF-based top-facing bevel
    highlights and inner-stroke depth, and tightened the drop shadow (`SHADOW_ALPHA = 0.14`).
  - Regenerated `module_user/resource/texture/bt.png` and `module_user/resource/vitaQmBTLite.rco`.

## [3.0.2] - 2026-11-28

Fixes a kernel connect-queue bug uncovered during real-hardware testing where toggling Bluetooth off
and back on caused the very first "Connect all" attempt to time out immediately and disconnect the
device.

### Fixed

- **Stale event flag after toggling Bluetooth (`module_kernel/src/connect_queue.c`)**:
  `attempt_device()` previously called `ksceKernelClearEventFlag(uid_bt_flag, 0xFFFFFFFF)`, which
  is a no-op on PS Vita because `ksceKernelClearEventFlag` clears bits via bitwise AND
  (`bits &= pattern`). Now passes `~BT_FLAG_BIT` so stale completion signals are actually cleared
  before each attempt.
- **Spurious queue wake-up on Bluetooth disable (`module_kernel/src/connect_queue.c`)**:
  `cq_abort()` previously raised `cancel_requested`, `uid_bt_flag`, and `uid_tick_flag` even while
  the queue was idle, spuriously waking `queue_thread` when Bluetooth was turned off and leaving
  `BT_FLAG_BIT` latched. Now checks `status.state == VQMBT_QUEUE_RUNNING` under the queue mutex
  before aborting and only signals `uid_bt_flag` (never `uid_tick_flag`).
- **Queue start/cancel race & mutex initialization (`module_kernel/src/connect_queue.c`)**:
  creates `vqmbt-cq-mutex` unlocked (`initCount = 0` instead of `1`), resets `cancel_requested`
  atomically under the mutex in `kvqmbt_queue_start()` instead of overwriting it in `queue_thread`
  after wake-up, and restores `VQMBT_QUEUE_IDLE` if `ksceKernelSetEventFlag` fails.
- **Debug layout log timing (`module_user/src/bt_impose.cpp`)**: delays the `#ifndef NDEBUG`
  `settled quick menu box` child dump to the second update frame so it logs after PAF's
  `Widget::UpdateRestruct()` finishes reordering.

## [3.0.1] - 2026-11-28

Fixes the boot hang on SceShell startup, places the Bluetooth block cleanly between the network
buttons and the brightness slidebar with proper separators, redraws the Bluetooth icon to match
native Quick Menu assets, and moves Bluetooth queries/actions onto a non-blocking background worker.

### Fixed

- **Boot hang on health warning screen**: `load_ui()` and `BtImpose::update()` previously cast
  `power_root + 0x54` to a function pointer and dereferenced it (a C++ no-op), jumping directly into
  data memory instead of loading the impose-root accessor pointer. Now dereferences as a
  pointer-to-function-pointer (`GetImposeRootFn*`), passes `g_impose_root` directly into `BtImpose`,
  and calls `VQMBT_TAI_NEXT` before releasing the startup hook.
- **Kernel module lookup**: `module_start()` now searches for `VQMBT_KERNEL_MODULE_NAME`
  (`vitaQmBTLite`, matching `module_kernel/exports.yml.in`) instead of `vitaQmBTLiteKernel`, so the
  plugin stays resident.
- **Block injection & lifecycle**: `impose_task()` stays queued until the Quick Menu box appears
  (up to 120 frames), refuses duplicate injections, cleans up failed constructions, and stops the
  worker cleanly on `module_stop()`.
- **Placement & separators**: uses PAF's deferred `Widget::SetBehind()` against the brightness
  group (`0xE792FA65`, falling back to `0xC3CCAD62` or the first slidebar), reuses the network
  block's trailing separator (`0xB97D057C`) above our block, and inserts one separator below our
  rows ahead of the brightness slider.
- **Busy indicator animation**: drives `paf::ui::BusyIndicator` with `Start()` / `Stop()` instead
  of `Show()` / `Hide()` so the native spinner actually animates while connecting/disconnecting.
- **Button labels & layout**: applies localized labels to both buttons, widens buttons to `200x48`
  starting disabled (`enable="0"`), aligns the icon (`anchor="1, 4" pos="0, 0"`) and title
  (`pos="44, 0"`) with system rows, and gives the status text fixed-width right alignment with
  condensing and ellipsis.
- **UI responsiveness**: offloads `bt_state_query()` and `kvqmbt_queue_start()` to a lazily-started
  lock-free background worker (created only on first Quick Menu open, sleeping when closed, zero
  PAF or file-I/O calls), skips paired-device scans when Bluetooth is off or a queue is running,
  applies optimistic button feedback immediately on click, and drains the kernel event ring every
  frame (including overflow notifications).

### Changed

- Redrew the Bluetooth icon (`tools/make_bt_icon.py` / `module_user/resource/texture/bt.png`) as an
  `80x80` frosted-white glyph with exact mitered rune geometry and a soft drop shadow matching Sony's
  Quick Menu icons and PSVshellPlus's `tex_icon_impose.png`.
- Regenerated `module_user/resource/vitaQmBTLite.rco`.

## [3.0.0] - 2026-08-28

Rebuilt the user module's UI layer from scratch following GrapheneCt's PSVshellPlus, and added the
reverse operation (disconnect all).

### Changed

- **Bootstrap** now matches PSVshellPlus (`PSVshellPlus_Shell/main.cpp`) instead of a background thread
  that slept 5 s and then polled: `module_start` only validates the install and hooks the
  `sceAVConfigRegisterCallback` import of SceShell; when the shell calls it we load our `.rco` on the
  main thread, resolve the impose root through `power_manage_plugin` and hook
  `paf_system_SupportsWiredEthernet`; that hook registers a one-shot main-thread task that builds the
  block when the Quick Menu opens. No thread, no polling, no sleep.
- **Block lifecycle** is an `Impose`-style object (`BtImpose`): it owns the widgets it added, refreshes
  itself from a single main-thread update callback at 4 Hz, and deletes itself as soon as the Quick
  Menu box is gone.
- **UI** is a two-row block with standard font sizes: row 1 is the bluetooth icon plus "Bluetooth
  devices" on the left and the状态 text on the right; row 2 holds two native buttons ("Connect all",
  "Disconnect all") and a busy indicator. Both buttons are locked while a queue runs and disabled when
  bluetooth is off; the status line is what reports progress.
- Buttons are real `_common_default_style_button` widgets bound to `ButtonBase::CB_BTN_DECIDE` and
  enabled/disabled with `ButtonBase::Enable()/Disable()`, so they get the system chrome, focus ring and
  button font.
- The separator is created from the impose plugin with its own separator style, the way PSVshellPlus
  does it, so it looks identical to the built-in lines.
- The bluetooth glyph was redrawn as white line art at 96x96 (matching the material of the built-in
  Quick Menu icons) and is no longer texture-compressed.
- `quickmenu_row.cpp`, `sce_shell.c`, `kmod_event.c` and the diagnostic build variants are gone; the
  user module is now `main.cpp` plus `bt_impose.cpp` and the unchanged pure-logic files.

### Added

- "Disconnect all": the kernel queue gained a mode, so it can walk the connected devices and call
  `ksceBtStartDisconnect()` on each one, waiting for the matching event. ABI bumped to 3.

## [2.0.7] - 2026-08-25

### Changed

- The row was rebuilt from GrapheneCt's [PSVshellPlus](https://github.com/GrapheneCt/PSVshellPlus)
  resource and impose code, which puts a native block into the very same Quick Menu box:
  - the row is a `group` with `layout_hint size="728, 70, 0"`, like the system rows;
  - the icon is a single plane carrying our texture with `scale_mode_x/y="1"` and `anchor="1, 4"`, so
    it lines up with the icons of the built-in rows;
  - title and status use `align="1, 0" adjust="2, 2" anchor="1, 4"` with `pos` relative to the row's
    left edge and vertical centre, which is why the status line (previously placed above the row and
    clipped) is now visible;
  - the action is a native `button` styled with `_common_default_style_button`, giving it the system
    chrome and font instead of a custom material;
  - the separator is created from the impose plugin
    (`CreateWidget(box, "plane", 0x7AC075F7, 0x26C7781E)` + `SetSize(835, 20)`) exactly like
    PSVshellPlus does, instead of drawing our own line;
  - a busy indicator spins while the connect queue runs.
- The geometry-dump variant is gone: it needed `Widget::GetPos()`, which hung the shell, and it is no
  longer necessary now that the layout follows a proven reference.

## [2.0.6] - 2026-08-25

### Fixed

- Opening the Quick Menu froze as soon as the row was created. 2.0.5 had put the action label into a
  plain `text` widget and attached the tap callbacks to it; `Handler::AddEventCallback()` on a text
  widget is not usable there. The action is an `image_button` again (the widget type that already
  worked in 2.0.4), with a transparent background so it carries no foreign material.
- The geometry dump moved out of the normal builds into its own variant: it calls
  `Widget::GetPos()`/`GetSize()`, and one bad argument there is enough to take the shell down.
- Repositioning now uses `Widget::SetParent(box, slidebar, flag)`, which is the call that changes a
  child's position in the parent's child list. Both flag values are tried and the result is verified by
  index (the log says which one put the row directly in front of the slidebar). `SetBehind()`, used in
  2.0.5, only affects drawing order: the log showed the row still at #15 with the slidebar at #5.

### Changed

- The separator is our own thin coloured plane instead of the system ruled-line texture, and the icon
  is a single plane carrying our texture with a white style (no inherited transparency). Both changes
  remove dependencies on system resources that may not be resident inside the Quick Menu.
- Debug artifact variants: `vitaQmBTLite.suprx` (plain), `vitaQmBTLite_dump.suprx` (plain + geometry
  dump), `vitaQmBTLite_reorder.suprx` (plain + SetParent reorder), `vitaQmBTLite_diag.suprx`
  (module_start only).

## [2.0.5] - 2026-08-25

### Fixed

- The Quick Menu (and then the whole LiveArea) froze after toggling bluetooth a few times. The row
  was repositioned by editing SceShell's child list by hand; that is gone. Sibling order is now set
  with PAF's own `Widget::SetBehind()`, and the resulting index is logged so a wrong position shows up
  in the log instead of on screen.
- Per-frame cost dropped: while the row is alive only a single `FindChild` runs per frame. The impose
  root walk happens only when the row must be (re)created, with a 120-frame retry cooldown, which
  removes the repeated `TemplateOpen` storms seen in the logs.
- The connect queue no longer runs while bluetooth is off (it used to spam
  `ksceBtStartConnect failed 0x802F1503`), and it aborts the remaining devices if bluetooth is turned
  off mid-run.

### Changed

- The action is now a plain right-aligned label instead of a custom `image_button`: the Quick Menu's
  own rows are text on the panel, and a custom button material looked out of place. A system separator
  line (`_common_texture_ruled_line`) is drawn at the bottom of the row, matching the built-in rows.
- The resource package moved to `ur0:data/vitaQmBTLite/vitaQmBTLite.rco`; the plugin still falls back
  to `ur0:tai/vitaQmBTLite.rco` so existing installs keep working.
- Debug builds dump widget geometry (type, id, size, position, child count) for our row and for a
  system row, so the layout can be corrected from a log.

## [2.0.4] - 2026-08-25

### Fixed

- The row never appeared because 2.0.3's worker thread waited for
  `taiGetModuleInfo("power_manage_plugin")`, which can never succeed: `power_manage_plugin` is a PAF
  plugin loaded from an RCO, not an ELF module, so the worker stayed in its wait phase forever and
  never registered the frame callback (hence the log stopping right after `Started`).
- Readiness for the Quick Menu is now decided inside the frame callback with
  `paf::Plugin::Find("power_manage_plugin")`, which simply returns NULL until it is loaded.

### Changed

- The row is inserted whenever the Quick Menu box can be found (the box only exists while the menu is
  built), instead of requiring `SceAppMgrAppState::isSystemUiOverlaid`; the overlay flag is still
  polled and logged, but no longer gates the work.
- New diagnostics, all on the shell main thread: a log line whenever the box lookup outcome changes
  (`power_manage_plugin not loaded` / `no interface 1` / `impose root unavailable` / `no quick menu
  box` / `quick menu box found`), overlay transitions, and a heartbeat every ~10 s with the frame
  count, overlay flag, appmgr result, box state and row pointer.

## [2.0.3] - 2026-08-25

### Fixed

- SceShell no longer dies when the plugin goes live. The worker thread used to build a PAF object
  (`new paf::common::MainThreadCall(...)`) from a non-main thread; allocating/constructing PAF objects
  off the shell main thread brings the shell down. (File logging and `ksceKernelCreateUserUid` were
  red herrings: the release build, which writes no log at all, failed the same way.)

### Changed

- Getting onto the shell main thread now uses `paf::common::MainThreadCallList::Register()` /
  `Unregister()` -- free functions in a namespace, exported by ScePaf and callable from any thread --
  the same mechanism other resident SceShell plugins use. The frame callback runs once per frame on the
  shell main thread and is where every PAF call and every log line happens now.
- The worker thread only: sleeps 5 s, waits for `ScePaf` and `power_manage_plugin` to become available
  (`taiGetModuleInfo`), registers the frame callback, then polls `_sceAppMgrGetAppState()` and the
  kernel event ring buffer, publishing atomics. No PAF, no logging, no allocations.
- The Quick Menu is only touched while `SceAppMgrAppState::isSystemUiOverlaid` reports an overlay (the
  quick menu is up), with a 30-frame warm-up after registration, so nothing pokes at widgets during
  boot.
- Boot-time logging reduced to a few lines; the full SceShell call-site dump moved to the
  `_diag` variant.

### Added

- `vitaQmBTLite_reorder.suprx` (debug build only): the same row, additionally relinked in front of the
  brightness slidebar. Relinking SceShell's child list is the most invasive step, so it ships as a
  separate artifact until the plain insertion is proven on hardware.

## [2.0.2] - 2026-08-25

### Fixed

- SceShell no longer hangs at the boot logo (for real this time; 2.0.1 only fixed a symptom). Bisecting
  on hardware showed that any activity of ours during the shell boot is fatal, even a single thread
  that immediately touches a mutex, writes to the log and calls bluetooth syscalls.

### Changed

- **No taiHEN hooks at all.** The Quick Menu is reached through PAF, exactly like QuickMenuReborn:
  `Plugin::Find("power_manage_plugin")->GetInterface(1)` gives the power manage root, its slot `+0x54`
  returns the impose root widget, and `FindChild(0x0EE0C8AF)` gives the Quick Menu body box.
- Nothing runs during boot except logging and a read-only inspection of SceShell. The only thread
  sleeps 5 seconds first (QuickMenuReborn uses 4), then drains the kernel event ring buffer and asks
  the shell main thread to poll.
- All PAF calls and all log lines happen on the shell main thread. The worker thread only sets atomic
  flags; there are no mutexes and no cached state any more (the kernel module owns the state and it is
  queried on demand).
- Diagnostic builds ship `vitaQmBTLite_diag.suprx` (module_start only), `vitaQmBTLite_boot.suprx`
  (adds the sleeping thread) and `vitaQmBTLite.suprx` (the full plugin).

## [2.0.1] - 2026-08-25

### Fixed

- SceShell no longer hangs at the boot logo. The user module used to wrap the kernel event flag with
  `ksceKernelCreateUserUid()` from a freshly created thread while SceShell was still starting, which
  deadlocked the shell. The kernel event channel is now a plain ring buffer polled by the user module,
  and the cross-process UID helpers are gone.

### Changed

- The SceShell hook no longer does any widget or PAF work: it only counts invocations and remembers the
  widget it was handed. Everything else happens on the shell main thread, driven by the polling thread.
  This removes the PAF re-entrancy (`Plugin::LoadSync` from inside `music_widget_init`) that could
  deadlock the Quick Menu.
- `sce_shell_start()` now validates the `bl` instruction before hooking, logs the decoded target, a
  prologue dump and every call target inside the first 0x1200 bytes of `quick_menu_init`.
- Diagnostic builds ship four plugins that boot progressively more of the plugin, so a single build can
  be bisected on hardware: `vitaQmBTLite_stage0.suprx` (read-only diagnostics), `_stage1` (adds the
  polling thread), `_stage2` (adds the counting hook) and `vitaQmBTLite.suprx` (the full plugin).

## [2.0.0] - 2026-08-25

Rewritten from scratch as a standalone plugin: QuickMenuReborn is gone, the Quick Menu row is injected
directly into SceShell's own widget tree.

### Added

- Native single-row UI in the Quick Menu, between the quick setting tiles and the brightness slidebar:
  Bluetooth glyph, title, live connection status and a "Connect all" button.
- "Connect all": serial background queue that reconnects every paired, currently disconnected device,
  driven by SceBtEvents and running on a kernel thread so it survives closing the Quick Menu.
- Cluster status text: `Not connected`, `Not connected (N paired)`, `Connected: <name>`,
  `Connected: <name> (+N)`.
- Button lock: disabled (dimmed, clicks ignored) while Bluetooth is off or the queue is running.
- Localization for English, Japanese, Simplified Chinese and Traditional Chinese, following the system
  language (`sceRegMgrSystemParamGetInt(0x37502)`).
- Debug builds log to `ux0:data/vitaQmBTLite.log`; release builds contain no logging at all.
- Host unit tests for the queue decisions, the row state machine, the string formatting and the
  translations.

### Changed

- `module_user` is now a C++ ScePaf plugin (no third-party plugin framework); `module_kernel` gained
  `connect_queue.c` and exposes ABI v2 (`kvqmbt_queue_start/cancel/status/state`,
  `VQMBT_EVENT_QUEUE_PROGRESS/DONE`).
- Build system: ScePaf headers and import stubs are generated at build time from a pinned ScePaf-RE
  release (`third_party/paf`), so the plugin builds with a stock VitaSDK.
- Log file path simplified to a single file.

### Removed

- `vendor/quickmenureborn`, `redist/quickmenureborn`, and every QMR API call.
- The QMR page/plane/button state machine (`qm_state.c`) and its tests.

## [1.0.0] - 2026-07-12

### Added

- Initial release.
