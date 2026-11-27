# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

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
