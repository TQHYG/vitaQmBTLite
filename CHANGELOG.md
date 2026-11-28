# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [3.0.1] - 2026-11-28

3.0.0 never showed the block: the user plugin bailed out at boot because it looked for a kernel module
name nothing registers. That is fixed, together with the four problems that would have kept the block
from looking right once it did load.

### Fixed

- **Kernel module lookup**: `module_start()` searched for `vitaQmBTLiteKernel`, but
  `module_kernel/exports.yml.in` registers the module as `@PROJECT_NAME@` (`vitaQmBTLite`), so the check
  always failed and the plugin returned `SCE_KERNEL_START_NO_RESIDENT`. The name is now handed down by
  CMake (`VQMBT_KERNEL_MODULE_NAME="${PROJECT_NAME}"`), which is the same variable the exports file is
  generated from, so the two cannot drift apart again. The return value of
  `_vshKernelSearchModuleByName()` is logged either way.
- **Block injection**: `impose_task` used to `Unregister()` itself (and clear `g_block_pending`) before
  it had even looked for the Quick Menu box, so a box that was not there yet meant "never try again".
  It now stays queued and retries on the next frame, gives up after 120 frames, refuses to inject a
  second block when one is already in the box, and deletes a half-built `BtImpose` instead of leaking
  it.
- **Button labels**: `I18N_BUTTON_CONNECT_ALL` and `I18N_BUTTON_DISCONNECT_ALL` were defined but never
  applied, so both buttons were created without text.
- **Separator order**: the separator is created before `TemplateOpen()`, so it ends up above the block
  instead of below it.
- **Placement**: the separator and both rows are moved in front of the brightness slidebar with PAF's
  own `Widget::SetParent()`, so the block sits between the network toggles and the sliders instead of at
  the bottom of the Quick Menu. The resulting child order is logged for field reports.
- **Layout**: the icon plane got the `align="1, 0"` it was missing (a texture-driven plane without it
  hangs off the row's left edge), the status text is bounded so a long device name can no longer run
  into the title, and the empty `label=""` attributes are gone.
- **Refresh latency**: the kernel's event ring is drained on every frame and a widget is only touched
  when what it shows actually changed, so the status line and the button states follow within a frame
  while the Quick Menu no longer re-lays out on every tick.

### Changed

- The bluetooth glyph was redrawn with flat stroke ends and mitered vertices (the previous one used
  round caps), at 48x48 -- the size the row draws it, because the plane uses `scale_mode="1"`
  (`SCALE_SURFACE`) and therefore ignores the layout size.
- `module_user/resource/vitaQmBTLite.rco` was regenerated.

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
