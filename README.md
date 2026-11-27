# vitaQmBTLite

A minimal, standalone Bluetooth quick-control for the PS Vita **Quick Menu**: one native-looking row,
between the quick setting tiles (airplane mode / Wi-Fi / Bluetooth) and the brightness slidebar, that
shows what is connected and can reconnect every paired device with a single tap.

No [QuickMenuReborn](https://github.com/Ibrahim778/QuickMenuReborn) dependency, no extra plugin
pages: the row is injected straight into the shell's own Quick Menu box, so scrolling, focus and
theming behave exactly like the built-in rows. Coexists with QuickMenuPlus and PSVshellPlus.

> [!TIP]
> Hold the **PS Button** to open the Quick Menu. The new "Bluetooth Devices" row sits right above the
> brightness slider.

## Features

- **Connection status at a glance**: `Not connected`, `Not connected (3 paired)`, `Connected: AirPods Pro`,
  `Connected: AirPods Pro (+1)`.
- **Connect all**: queues every paired, currently disconnected device. The queue runs on a kernel thread,
  one device at a time (the Bluetooth stack only accepts one host-initiated connection), and keeps going
  after you close the Quick Menu and go back to your game.
- **Native look**: the button uses the system list material; the labels use the system font. Only the
  small Bluetooth glyph is bundled with the plugin.
- **Fail-safe**: if anything goes wrong (unsupported firmware, missing resource file, hook refused) the
  plugin logs it and leaves the Quick Menu untouched.
- **Localized**: English, Japanese, Simplified Chinese, Traditional Chinese (everything else falls back to
  English), following the system language.

## Install

Download the files for the latest version from the releases page:
https://github.com/TQHYG/vitaQmBTLite/releases/latest

<!-- INSTALL-BEGIN -->

Upload the three files to your PS Vita:

| File                | Vita Folder                  |
| ------------------- | ---------------------------- |
| vitaQmBTLite.skprx  | `ur0:tai/`                   |
| vitaQmBTLite.suprx  | `ur0:tai/`                   |
| vitaQmBTLite.rco    | `ur0:data/vitaQmBTLite/`     |

(The plugin also accepts the `.rco` in `ur0:tai/`, which is where 2.0.4 and older expected it.)

Then add this to your taiHEN config file (typically `ur0:tai/config.txt`):

```
*KERNEL
ur0:tai/vitaQmBTLite.skprx

*main
ur0:tai/vitaQmBTLite.suprx
```

Then reboot the PS Vita.

<!-- INSTALL-END -->

If SceShell fails to start with the plugin enabled, hold **L** during boot to bypass taiHEN plugins and
remove the two lines from `config.txt`.

## Downloads

Every CI run publishes two builds:

| Build   | Logging                                                  |
| ------- | -------------------------------------------------------- |
| release | none                                                     |
| debug   | writes `ux0:data/vitaQmBTLite.log` (Tsubomi/Cat-A-Log)   |

Use the debug build when reporting a problem; the log contains the firmware NID, the hook address and a
dump of the Quick Menu box children.

### Diagnostic stages (debug build)

The debug artifact also ships variants that boot progressively more of the plugin, so a boot problem
can be bisected on hardware by pointing the config line at one of them:

| File                        | Boots                                                        |
| --------------------------- | ------------------------------------------------------------ |
| `vitaQmBTLite_diag.suprx`   | only the SceShell read-only diagnostics                      |
| `vitaQmBTLite_worker.suprx` | + the worker thread (module/appmgr polling, no PAF at all)   |
| `vitaQmBTLite.suprx`        | + the Quick Menu row, appended at the end of the menu        |
| `vitaQmBTLite_reorder.suprx`| + moves the row in front of the brightness slidebar (PAF SetBehind) |

`vitaQmBTLite.skprx` and `vitaQmBTLite.rco` are the same for all variants.

## Build

Requires [VitaSDK](https://vitasdk.org/), CMake 3.28+, Python 3, `patch` and a host C++ compiler.

```sh
export VITASDK=/path/to/vitasdk
export PATH="$VITASDK/bin:$PATH"
make build   # debug + release plugins and the .rco
make test    # host unit tests (cmocka + fff)
make lint    # clang-tidy + clang-format
```

The ScePaf headers and import stubs are generated at build time from
[GrapheneCt/ScePaf-RE](https://github.com/GrapheneCt/ScePaf-RE) — see
[`third_party/paf/README.md`](third_party/paf/README.md). The row layout lives in
`module_user/resource/vitaQmBTLite.xml`; run `make rco` to regenerate the committed
`vitaQmBTLite.rco` after editing it.

## Attributions

- [GrapheneCt/ScePaf-RE](https://github.com/GrapheneCt/ScePaf-RE) — the ScePaf reverse engineering
  headers and NID database the UI is built on.
- [Princess-of-Sleeping](https://github.com/Princess-of-Sleeping) — `vitasdk-paf-component` (the VitaSDK
  compatibility patch for those headers) and `psp2cxml-tool` (resource compiler).
- [Robpol86/vitaQmBluetooth](https://github.com/Robpol86/vitaQmBluetooth) — the kernel-side Bluetooth
  driver layer this plugin started from.
