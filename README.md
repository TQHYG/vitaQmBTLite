# vitaQmBTLite

A minimal, standalone Bluetooth quick-control block for the PS Vita **Quick Menu**: a native-looking
two-row section placed between the network toggle buttons (flight mode / Wi-Fi / Bluetooth) and the
brightness slidebar, showing live connection status and letting you connect or disconnect all paired
devices with a single tap.

No [QuickMenuReborn](https://github.com/Ibrahim778/QuickMenuReborn) dependency, no extra plugin
pages: the block is injected straight into SceShell's own Quick Menu box, so scrolling, focus and
theming behave like the built-in rows. Coexists with QuickMenuPlus and PSVshellPlus.

> [!TIP]
> Hold the **PS Button** to open the Quick Menu. The "Bluetooth devices" block sits right between
> the network buttons and the brightness slider.

## Features

- **Native Quick Menu block**:
  - **Row 1**: system-style Bluetooth icon and "Bluetooth devices" title on the left, live status on
    the right (`Bluetooth is off`, `Not connected`, `Connected: <name>`, `Connected: <name> (+N)`,
    `Connecting…`, `Disconnecting…`).
  - **Row 2**: native **Connect all** and **Disconnect all** buttons plus a native busy spinner.
- **Responsive & non-blocking**: Bluetooth state queries and queue triggers run off SceShell's UI
  thread, while kernel events wake the UI immediately so status text and button states stay live
  without stuttering.
- **Background kernel queue**: connects or disconnects paired devices serially on a kernel thread
  (`ksceBtStartConnect` only accepts one host-initiated connection at a time) and keeps running
  after you close the Quick Menu.
- **Fail-safe**: if the resource package or kernel module is missing, the plugin logs the reason and
  leaves SceShell untouched.
- **Localized**: English, Japanese, Simplified Chinese, and Traditional Chinese (other system
  languages fall back to English).

## Install

Download the files for the latest version from the releases page:
https://github.com/TQHYG/vitaQmBTLite/releases/latest

<!-- INSTALL-BEGIN -->

Upload the three files to your PS Vita:

| File                | Vita Folder                  |
| ------------------- | ---------------------------- |
| `vitaQmBTLite.skprx` | `ur0:tai/`                  |
| `vitaQmBTLite.suprx` | `ur0:tai/`                  |
| `vitaQmBTLite.rco`   | `ur0:data/vitaQmBTLite/`    |

> [!NOTE]
> Make sure the directory `ur0:data/vitaQmBTLite/` exists and always update `vitaQmBTLite.rco`
> alongside the `.suprx` and `.skprx` files.

Then add this to your taiHEN config file (typically `ur0:tai/config.txt`):

```ini
*KERNEL
ur0:tai/vitaQmBTLite.skprx

*main
ur0:tai/vitaQmBTLite.suprx
```

Then reboot the PS Vita.

> [!TIP]
> If SceShell fails to start with the plugin enabled, hold **L** during boot to bypass taiHEN
> plugins and remove the two lines from `ur0:tai/config.txt`.

<!-- INSTALL-END -->

## Downloads

Every CI run publishes two builds:

| Build   | Logging                                                  |
| ------- | -------------------------------------------------------- |
| release | none                                                     |
| debug   | writes `ux0:data/vitaQmBTLite.log` (Tsubomi/Cat-A-Log)   |

Use the debug build when reporting a problem; the log records the bootstrap steps, the resource plugin
load, and every queue action.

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
[`third_party/paf/README.md`](third_party/paf/README.md). The block layout lives in
`module_user/resource/vitaQmBTLite.xml`; run `make rco` to regenerate the committed
`vitaQmBTLite.rco` after editing it.

## Attributions

- [GrapheneCt/ScePaf-RE](https://github.com/GrapheneCt/ScePaf-RE) — the ScePaf reverse engineering
  headers and NID database the UI is built on.
- [Princess-of-Sleeping](https://github.com/Princess-of-Sleeping) — `vitasdk-paf-component` (the VitaSDK
  compatibility patch for those headers) and `psp2cxml-tool` (resource compiler).
- [Robpol86/vitaQmBluetooth](https://github.com/Robpol86/vitaQmBluetooth) — the kernel-side Bluetooth
  driver layer this plugin started from.
