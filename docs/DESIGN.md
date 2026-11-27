# vitaQmBTLite 架构重构方案（已实施）

> 目标运行环境：PS Vita **3.65 Enso（retail，`SceShell` module_nid = `0x5549BF1F`）**
>
> 本文件是实现前的设计稿，现已按此实现。实现过程中与本文有出入的地方集中在 §12「实施结果与设计差异」，
> 其余章节保留原始设计意图，便于后续维护者理解取舍。

---

## 0. 一句话结论

删掉 QuickMenuReborn（QMR）全部内容，`module_user` 从 "QMR 页面插件" 改写为 **resident SceShell 用户插件（C++/ScePaf）**：
用 taiHEN 在 `quick_menu_init` 的已知 `bl` 点挂链式 hook，拿到 Quick Menu 的 `ui::Box`（`0x0EE0C8AF`），
把我们自己的 **一行原生风格控件**（图标 + 标题 + 状态文本 + 右侧按钮）插入到"3 个快捷图块"与"亮度滑块"之间；
`module_kernel` 保留蓝牙驱动层，并新增**内核侧串行连接队列**（后台线程 + `SceBtEvent` 握手），
用户插件只负责"发命令 / 显示状态"。

---

## 1. 调研结论（已在本机 Debian 构建机实测，非推测）

### 1.1 QMR 必须整体移除的原因

* 现仓库 `module_user` 的所有 UI 都建立在 `libQuickMenuReborn_stub_weak.a` + `qmr_plugin.rco` 之上：
  QMR 自己维护一个独立页面/滚动容器，QMR 进程内注册 widget、动画、事件回调。
  `module_user/src/{quickmenu.c,qm_state.c,qm_ids.h}` 100% 是 QMR API 的封装。
* QMR 的 `qm_reborn.h` 不提供"往原生 `0x0EE0C8AF` 里插行"的能力，也无法保证与 QMP/PSVshellPlus 的
  原生容器滚动/焦点链共存 → 与需求 §一.5 直接冲突。
* 结论：`vendor/quickmenureborn`、`redist/quickmenureborn`、`qm_*`、`quickmenu.c` 全部删除，
  用户插件改为直接操作 ScePaf 原生控件。

### 1.2 VitaSDK 自带的 ScePaf 不够用（关键约束）

现代 VitaSDK 的 `libScePaf_stub.a` / `_weak.a` 只有 **123** 个导出（`sce_paf_*` 字符串函数、
`ScePafResource` getter、`scePafWidgetSetFontSize`）。
QMP 当年用的 `ScePafStdc/ScePafToplevel/ScePafWidget_stub_weak` 三件套在当前 vdpm 里**已不存在**，
所以"照抄 QuickMenuPlus 的 CMakeLists"在今天的 CI 上会直接链接失败。

### 1.3 已实测通过的替代构建链（4000+ 个 ScePaf 符号）

```
GrapheneCt/ScePaf-RE  @ b76d6ae00516b107d37e7e8a1a16211e3b729a07
        + vitasdk_2.patch (来自 Princess-of-Sleeping/vitasdk-paf-component)
        ├── include/                              -> C++ 头（paf::Plugin / paf::ui::* 完整类布局）
        └── lib/*.emd  --(emd2yml, host C++)-->   ScePaf.yml
                          --(vita-libs-gen)-->    stubs/  --make-->  libScePaf_stub_weak.a (3703 symbols)
```

已在构建机上验证：

| 验证项 | 结果 |
|---|---|
| `emd2yml` 生成 `ScePaf.yml`（名称 SHA1 反推 NID） | OK，4380 行，170 条 `# wrong name` 需忽略 |
| 现代 VitaSDK `vita-libs-gen` 接受该 yml | OK |
| `make` 生成 `libScePaf_stub_weak.a` | OK（`libScePaf/SceAppSettings/SceCommonGuiDialog/ScePafWebMapView/SceWebUIPlugin`） |
| `arm-vita-eabi-g++` 编译 `#include <paf.h>` | OK（需 `-include limits -fshort-wchar -fno-rtti -fno-exceptions "-D__declspec(x)="`） |
| 链接 + `.vitalink` 导入段生成 | OK（`-nostdlib -nostartfiles -Wl,-q -Wl,-e,module_start`） |
| `Princess-of-Sleeping/psp2cxml-tool` 本机构建 | OK（host 工具，XML → `.rco`） |
| `Plugin::Find` / `Plugin::CreateWidget` / `Widget::GetChild` / `Widget::GetTypeName` / `Text::SetString` / `Widget::SetSize|SetColor` / `Handler::*EventCallback` 均在 stub 中 | OK |

所以：**纯 CMake + 现代 VitaSDK + 三个公开仓库（固定 commit）即可在 GitHub Actions 上完成编译，不需要 DolceSDK、不需要 Sony 官方 SDK。**

### 1.4 固件偏移（沿用 QMP 已验证表，仅 3.65 为必测路径）

```c
// SceShell seg0 + NID 表（3.60–3.73 retail / testkit / devkit），与 QMP 一致：
0x5549BF1F (3.65 retail) -> quick_menu_init = seg0 + 0x14C460

// quick_menu_init 内部相对偏移（3.60–3.73 结构一致，QMP 生产环境验证）：
quick_menu_init + 0x012C : bl  bg_plane_init
quick_menu_init + 0x044E : Power widget 开关（cmp r0,r0 注入点，本插件不使用）
quick_menu_init + 0x05B8 : bl  btn_init               (电源按钮)
quick_menu_init + 0x0C1E : bl  vol_widget_init        (PSTV 音量滑块，仅 Dolce)
quick_menu_init + 0x1006 : bl  music_widget_init      <-- 本插件使用的挂钩点
```

**为什么用 `+0x1006`（`music_widget_init`）而不是别的：**

1. 它是 QMP 唯一一个"在手持机上无条件执行、且签名已知"的 `bl` 点：
   `int music_widget_init(int r0, ui::Widget *parent)`，第 2 参数是 `0x0EE0C8AF` 的祖先容器，
   可以稳定反查到 Box，**不需要**假设 `quick_menu_init` 的 ABI（QMP 也没假设）。
2. 它在亮度滑块之后执行 → 此刻 Box 里"3 图块 + 亮度滑块"都已就绪，可安全做位置判定。
3. QMP 也 hook 这个地址，但它的 hook 内部严格 `TAI_NEXT` 下传（见 §6），双向可共存。
4. **不注入任何指令字节**（QMP 用 `taiInjectAbs` 改 `+0x44E`/`+0x186`，我们一个都不碰）。

---

## 2. 重构后的仓库结构

```
.github/workflows/ci.yml            改：新增 paf / rco 两步 + 缓存 + 产物加 .rco
.github/actions/vitasdk            不动
.github/actions/paf-component      新：解析/生成 ScePaf 头与 stub（可缓存，见 §8）
cmake/common.cmake                 改：加 CXX、PAF 编译选项封装、rco 规则
CMakeLists.txt                     改：LANGUAGES C CXX；add_subdirectory(third_party/paf) 等
include/log.h, logfile.h           保留
include/sce_const.h                保留（设备状态枚举）
include/vqmbt.h                    改：ABI v2（见 §3.1）
module_kernel/
  CMakeLists.txt                   改：加 connect_queue.c
  src/main.c                       改：启动 connect_queue
  src/bluetooth.c                  基本不动（驱动层，已验证）
  src/bt_event.c                   改：把 CONNECT_RESULT/DISCONNECT 也喂给队列状态机
  src/umod_callback.c              改：新增队列事件
  src/connect_queue.c / .h         新：内核串行连接队列（真正干活的地方）
module_user/                       全量重写（C + C++ 混合）
  CMakeLists.txt                   改
  resource/vitaQmBTLite.xml         新：单文件 UI 资源（1 个 template）
  resource/texture/bt.png           新：64x64 蓝牙图标（白色，由样式着色）
  resource/vitaQmBTLite.rco         生成的资源包（提交入仓库，`make rco` 重新生成）
  src/main.c                       新：module_start/stop
  src/sce_shell.c / .h            新：偏移表 + taiHook + TAI_NEXT
  src/quickmenu_row.cpp / .h      新：ScePaf UI（找 Box / TemplateOpen / 排序 / 文案 / 按钮事件）
  src/ui_state.c / .h             新：纯逻辑（状态 → 文案 key / 按钮可用性），host 可测
  src/i18n.c / .h                 新：系统语言 → 文案表
  src/kmod_event.c / .h           保留（内核事件线程）
  src/logfile.c / log.h, logfile.h 保留
tests/module_user/                重写：ui_state / i18n / connect_queue 纯逻辑单测（cmocka+fff，沿用现有框架）
tests/module_kernel/test_bluetooth.c 保留
vendor/quickmenureborn            删除
redist/quickmenureborn            删除
third_party/paf/CMakeLists.txt    新：抓 ScePaf-RE(pinned) → patch → emd2yml → vita-libs-gen → stub target
third_party/paf/patches/scepaf-re-vitasdk.patch 新：= vitasdk_2.patch（随仓库保存，避免上游漂移）
third_party/paf/tools/emd2yml.py  新：Python 重写的 emd2yml（与上游 C++ 工具输出逐条一致，已核对）
third_party/paf/overrides/        新：VitaSDK 兼容头覆盖 + 强制包含前置头
tools/build_rco.sh                新：本机构建 psp2cxml-tool 并生成 rco（仅编辑资源时需要）
tools/make_bt_icon.py             新：生成 bt.png（纯标准库，无 Pillow 依赖）
```

部署产物（3 个文件）：

```
ur0:tai/vitaQmBTLite.skprx        *KERNEL
ur0:tai/vitaQmBTLite.suprx        *main
ur0:tai/vitaQmBTLite.rco          （suprx 内部以绝对路径加载）
```

> 需求里写的是"输出 .skprx 与 .suprx"，本方案**额外**产出 1 个小 rco（~3–6 KB）。
> 原因见 §5.1：没有 rco 就无法保证"原生风格"。若你坚持零额外文件，见 §10-Q2 的备选方案。

---

## 3. 内核侧设计（`module_kernel`）

### 3.1 `include/vqmbt.h`（ABI v2）

```c
#define VQMBT_ABI_VERSION   2
#define VQMBT_MAX_DEVICES   8
#define VQMBT_SCE_DEVICE_NAME_MAX 0x79

typedef enum VqmbtError : int {
    VQMBT_ERROR_INVALID_ARGUMENT = (int)0x80690001,
    VQMBT_ERROR_KERNEL_SIDE,
    VQMBT_ERROR_KERNEL_SIDE_NOT_CONNECTABLE,
    VQMBT_ERROR_KERNEL_SIDE_BUSY,
    VQMBT_ERROR_CB_OVERFLOW,
    VQMBT_ERROR_NOT_READY,
    VQMBT_ERROR_BLUETOOTH_OFF,      // 新
    VQMBT_ERROR_QUEUE_RUNNING,      // 新
    VQMBT_ERROR_GENERAL_FAILURE,
} VqmbtError;

typedef struct VqmbtDeviceInfo {          // 不变
    char name[VQMBT_SCE_DEVICE_NAME_MAX];
    unsigned int mac0, mac1;
    VqmbtInferredDevState state;
} VqmbtDeviceInfo;

/* ---------- 新增：串行连接队列 ---------- */
typedef enum VqmbtQueueState : int {
    VQMBT_QUEUE_IDLE = 0,     // 从未启动 / 已复位
    VQMBT_QUEUE_RUNNING,      // 后台线程正在逐个尝试
    VQMBT_QUEUE_DONE,         // 跑完（含全部失败）
    VQMBT_QUEUE_CANCELLED,    // 被 cancel / 蓝牙被关闭
} VqmbtQueueState;

typedef struct VqmbtQueueStatus {
    VqmbtQueueState state;
    int total;       // 本次需要尝试的设备数
    int done;        // 已处理完的
    int connected;   // 成功
    int failed;      // 失败 / 超时
    int skipped;     // 已在连接中、仅从机可发起、蓝牙关闭等
    unsigned int cur_mac0, cur_mac1;   // 当前处理中的设备（0 = 无）
} VqmbtQueueStatus;

/* ---------- syscall（user -> kernel） ---------- */
VqmbtInferredDevState kvqmbt_device_state(unsigned int mac0, unsigned int mac1);
int  kvqmbt_get_paired_devices(VqmbtDeviceInfo *info, int info_size);
bool kvqmbt_bluetooth_state(void);

int  kvqmbt_queue_start(void);                       // 0 / QUEUE_RUNNING / BLUETOOTH_OFF
int  kvqmbt_queue_cancel(void);
int  kvqmbt_queue_status(VqmbtQueueStatus *out);     // 拷回用户态
VqmbtQueueState kvqmbt_queue_state(void);            // 轻量轮询用

// 保留（内部使用 / 未来扩展，行为不变）
int  kvqmbt_connect_device(unsigned int mac0, unsigned int mac1);
int  kvqmbt_disconnect_device(unsigned int mac0, unsigned int mac1);
int  kvqmbt_read_event(VqmbtEvent *event, int num_events);
SceUID kvqmbt_get_wrapped_event_flag(void);
void kvqmbt_unwrap_event_flag(void);
```

`VqmbtEvent` 扩展为：

```c
typedef enum VqmbtEventId : unsigned int {
    VQMBT_EVENT_NONE = 0,
    ... /* 原有 1..9 不变，保持向后语义 */ 
    VQMBT_EVENT_QUEUE_PROGRESS = 10,   // arg0=done arg1=total arg2=connected
    VQMBT_EVENT_QUEUE_DONE     = 11,   // arg0=connected arg1=failed arg2=skipped
} VqmbtEventId;

typedef struct VqmbtEvent {
    VqmbtEventId id;
    unsigned int mac0, mac1;
    unsigned int arg0, arg1, arg2;     // 新（ABI v2）
} VqmbtEvent;
```

> `vqmbt.h` 是唯一跨模块头，改动一次即可；`export` 表由 `exports.yml.in` 自动生成，无需手写。

### 3.2 为什么"一键连接"放在内核线程（而不是用户插件线程）

| | 用户插件线程（SceShell 进程内） | **内核线程（本方案）** |
|---|---|---|
| 回到游戏后 SceShell 被降优先级/挂起 | 可能被拖延，玩家感知为"没反应" | 内核线程优先级独立，稳定推进 |
| `SceBtEvent` 回调位置 | 本来就在内核 `bt_event.c` | 同进程，零 IPC 抖动 |
| 快速菜单被销毁 | 线程若持有 UI 上下文易 UAF | 队列与 UI 完全解耦 |
| 与需求"关闭快速菜单后继续" | 需要额外保证 | 天然满足 |

### 3.3 `connect_queue.c` 状态机（核心，纯逻辑可 host 测试）

```
kvqmbt_queue_start():
  if ksceBtGetConfiguration() != 0x9            -> VQMBT_ERROR_BLUETOOTH_OFF
  if state == RUNNING                           -> VQMBT_ERROR_QUEUE_RUNNING
  count = ksceBtGetRegisteredInfo(0, 0, list, VQMBT_MAX_DEVICES)
  cand[] = { d | ksceBtGetConnectingInfo(d) == DISCONNECTED(1) }        // 跳过已连接/正在连接
  if cand empty -> state = DONE, emit QUEUE_DONE(0,0,0)
  state = RUNNING, total = |cand|, idx = 0
  ksceKernelSetEventFlag(queue_tick_flag, 1)    // 唤醒 worker

worker thread (ksceKernelCreateThread, prio 0x96, stack 0x2000):
  for (; idx < total; idx++):
    cur = cand[idx]
    ret = ksceBtStartConnect(cur.mac0, cur.mac1)
    switch ret:
      case >= 0:                      // 异步发起成功
         wait event flag `bt_done_flag` | timeout 15s
         · CONNECT_RESULT(mac==cur, unk1==0x00)  -> connected++
         · CONNECT_RESULT(mac==cur, 其它)        -> failed++
         · DISCONNECT(mac==cur)                  -> failed++
         · timeout                               -> failed++  (并 ksceBtStartDisconnect 兜底清理)
      case SCE_BT_ERROR_CONNECT_START_NOT_CONNECTABLE: skipped++     // 仅从机可发起，直接跳过
      case SCE_BT_ERROR_CONNECT_START_BUSY:            // 协议栈忙：25ms 退避重试，最多 4 次
                                                       // 仍 BUSY -> skipped++
      default:                                         failed++
    emit QUEUE_PROGRESS(done=idx+1, total, connected)
    if bluetooth turned off -> state=CANCELLED, break
  state = DONE, emit QUEUE_DONE(connected, failed, skipped)
```

* 事件来源：`bt_event.c` 的 `handle_event()` 在 `CONNECT_RESULT` / `DISCONNECT` 分支里调用
  `connect_queue_on_bt_event(ev)`（只对该事件的 mac 与 `cur` 匹配时置位 `bt_done_flag` 并记录结果）。
* **绝不**在同步 `for` 循环里连续 `ksceBtStartConnect`，符合需求 §一.3。
* 单次 15 s 超时 ≈ Sony 原生连接超时（事件日志显示超时后系统回 `unk1=0x04`）。
* 整个过程 `ksceKernelDelayThread(…)`/事件标志等待，不使用忙等。
* 队列状态用一把 lw mutex 保护；`kvqmbt_queue_status` 用 `ksceKernelCopyToUser` 回拷。

---

## 4. 用户侧设计（`module_user`）

### 4.1 组件与职责

| 文件 | 职责 |
|---|---|
| `main.c` | `module_start/stop`：初始化日志、注册 hook、启动内核事件线程；失败 ⇒ 只记日志，**返回 SUCCESS**（绝不阻断 SceShell 启动） |
| `sce_shell.c` | 偏移表 + `taiGetModuleInfo("SceShell")` + `taiHookFunctionOffset(+0x1006 的 bl 目标)`；`TAI_NEXT` 封装；`module_stop` 时 `taiHookRelease` |
| `quickmenu_row.cpp` | 全部 ScePaf 交互：加载我们的 rco、`TemplateOpen` 进 Box、定位/排序、文案/颜色/可用性、按钮事件回调、主线程任务调度 |
| `ui_state.c` | **纯逻辑**：输入（蓝牙开关、设备表、队列状态、语言）→ 输出（标题文案 key、状态文案 key+参数、按钮是否可用、按钮文案 key）。零依赖，host 单测 |
| `i18n.c` | `sceRegMgrUtilityGetInt(0x37502,&lang)` → 20 槽文案表（zh-Hans/zh-Hant/ja 完整，其余 fallback 英文） |
| `kmod_event.c` | 复用：事件线程，把内核事件分发给 `ui_state` 与 UI 刷新请求 |

> C++ 只出现在 `quickmenu_row.cpp`（PAF 是 C++ 类布局，必须）；其余保持 C，便于 host 单测与 lint。

### 4.2 注入时序（一次快速菜单打开 = 一次重建）

```
SceShell: ... quick_menu_init()
  ├─ +0x012C bl bg_plane_init
  ├─ (3 个快捷设置图块，SceShell 内部)
  ├─ 亮度滑块 (progressbar_touch)
  └─ +0x1006 bl music_widget_init  ──► [我们 hook]
                                        │ 1. TAI_NEXT(...)  // 先让原逻辑 / QMP 逻辑跑完
                                        │ 2. root = parent（第 2 参数）
                                        │ 3. box  = FindById(root, 0x0EE0C8AF)
                                        │ 4. if (FindById(box, ID_ROW) != NULL) -> 已插过，直接刷新文案并 return（幂等）
                                        │ 5. 确保 rco 插件已加载（首次：Framework/Plugin::LoadSync）
                                        │ 6. TemplateOpen(box, TEMPLATE_ROW) -> row（自动 append 到 box 子表末尾）
                                        │ 7. target = DFS(box) 第一个 type ∈ {progressbar_touch, slidebar,
                                        │             image_slidebar} 的控件（= 亮度滑块）
                                        │    top    = target 在 box 下的顶层祖先
                                        │    if (top && top != row) 把 row 的节点 splice 到 top 之前
                                        │    else                    保持末尾（记录日志，可配 row_position=end）
                                        │ 8. 绑定按钮事件（EV_POINT_RELEASE / 0x10000008 等价语义）
                                        │ 9. 首次状态刷新（BG 关 / 设备表 / 队列状态）
                                        └─ return TAI_NEXT(...) 的返回值
```

* **幂等**：快速菜单每次打开都会重新 `quick_menu_init`，row 随 Box 一起销毁；用
  `FindById(box, ID_ROW)` 判定即可，无需自己释放（父容器销毁会连带销毁子控件 —— 这是 PAF 的
  `WidgetParam::delete_cb` 语义，QMR/PAF 通用做法）。
* **失败即降级**：任一环节失败只写日志、返回，不 patch 指令、不改原生控件属性 ⇒ QMP/PSVshellPlus/原生
  快速菜单功能完全不受影响。
* 因为只用 `taiHookFunctionOffset` + `TAI_NEXT`，**不占用** `0x0EE0C8AF`、不动 `power_manage_plugin` 接口。

### 4.3 UI 规格（单行，左信息 / 右按钮）

```
┌───────────────────────────────────────────────────────────────┐   ← Box 子项，全宽
│ [BT icon 40x40]  蓝牙设备                        ┌───────────┐ │
│                  已连接：AirPods Pro (+1)        │ 连接所有设备│ │
│                                                  └───────────┘ │
└───────────────────────────────────────────────────────────────┘
```

* 左列：`plane`(icon, 用我们 rco 里的 `texture_bt`) + 两个 `text`
  * 标题字号 ~26（与原生行标题同级），副标题字号 ~20、透明度 0.75
* 右列：`image_button`，底色走系统 `_common_texture_list_70px`（设置列表同款材质），
  文字用其子 `text`；圆角/高亮/音效都来自系统资源 ⇒ 与原生按钮一致。
* 高度 ~64，宽度随 Box（`layout_hint size="835,64"`，先用 QMR 实测过的 `SCE_PLANE_WIDTH=835`）。
* 三态：
  | 状态 | 标题 | 副标题 | 右按钮 |
  |---|---|---|---|
  | 蓝牙关闭 | 蓝牙设备 | 蓝牙已关闭 | 置灰（`SetColor` α=0.35）+ 回调内直接 return |
  | 已连接 0 台 | 蓝牙设备 | 未连接（N 台已配对） | 可用："连接所有设备" |
  | 已连接 1 台 | 蓝牙设备 | 已连接：AirPods Pro | 可用，文案可配 |
  | 已连接 N 台 | 蓝牙设备 | 已连接：AirPods Pro (+2) | 同上 |
  | 队列运行中 | 蓝牙设备 | 正在连接 2/4 … | 锁定（置灰 + "连接中…"）+ 拦截点击 |
  | 队列完成（3s 内） | 蓝牙设备 | 已连接：xxx（或 未能连接任何设备） | 恢复 |
* 溢出：设备名做 24 字符截断 + `…`（`text` 属性 `ellipsis="1"` 另加代码侧截断，双保险）。

### 4.4 线程模型 / 主线程约束

* PAF 控件只能在 SceShell 主线程改：内核事件线程只更新 `atomic` 状态 + 通过
  `paf::common::main_thread_call`（ScePaf-RE `paf/common/main_thread_call.h`）投递一次"刷新 UI"任务，
  由主线程读 `atomic` 再 `SetString/SetColor`。
* 队列状态轮询：不在 UI 上做定时器，完全由内核 `QUEUE_PROGRESS/QUEUE_DONE` 事件驱动，
  另加"快速菜单打开时的一次性快照查询"。

---

## 5. 资源与 RCO（唯一新增产物）

### 5.1 为什么必须有自己的 rco

* `Plugin::CreateWidget(parent, type, name, style_id)` 的 `style_id` 必须在**某个已加载 plugin** 的资源空间里
  存在；系统 `impose_plugin` 的 style ID 是未公开的固件常量（QMP 里也只出现 5 个模板 ID 的注释），
  无法在没有实机反复试探的情况下可靠使用。
* 反过来，`_common_texture_*` / `_common_style_*`（系统公共资源）**可以**在我们自己的 rco XML 里引用
  ——`devnoname120/livearea-search`、QMR 都这么做，实机验证过 ⇒ 用"自己的 rco + 系统材质"即可做到原生外观。
* 体积代价：一个 template + 一张 48×48 png，rco ≈ 3–6 KB。

### 5.2 `module_user/resource/vqmbt_ui.xml`（草案骨架）

```xml
<resource version="0.1" type="normal" id="vqmbt_ui">
  <pagetable/>
  <templatetable>
    <template fast_open="1" id="vqmbt_row_template">
      <plane style="style_row" id="plane_row">
        <layout_hint size="835,64" pos="0,0"/>

        <plane style="style_icon_bg" id="plane_icon">
          <layout_hint align="1,1" anchor="1,1" size="44,44" pos="14,0"/>
          <image_simple style="style_icon" id="image_icon">      <!-- texture_bt -->
            <layout_hint size="44,44"/>
          </image_simple>
        </plane>

        <text style="style_title" id="text_title">
          <layout_hint align="1,1" anchor="1,1" size="520,30" pos="70,12"/>
        </text>
        <text style="style_status" id="text_status">
          <layout_hint align="1,1" anchor="1,1" size="520,24" pos="70,-14"/>
        </text>

        <image_button style="style_button" id="button_connect">
          <layout_hint align="2,1" anchor="2,1" size="230,44" pos="-10,0"/>
          <text style="style_button_text" id="text_button"/>
        </image_button>
      </plane>
    </template>
  </templatetable>
  <!-- styletable: style_* 只引用 _common_* 系统材质 + 我们自己的 texture_bt -->
  <texturetable>
    <texture src="texture/bt.png" compress="on" id="texture_bt" type="texture/png"/>
  </texturetable>
</resource>
```

* 具体 `style_*` 属性（字号/颜色/材质）在实施阶段以 paf_samples 的 XML 为模板微调。
* 构建期由 `psp2cxml-tool`（pinned commit，host 构建）生成 `vqmbt_ui.rco`，**不提交二进制**。

---

## 6. 与 QuickMenuPlus / PSVshellPlus 的共存策略（硬性要求逐条对应）

| 要求 | 落实方式 |
|---|---|
| 不破坏 `0x0EE0C8AF` 滚动容器 | 只做 `FindById` + `TemplateOpen` + 子表 `splice`；不改其属性、不替换其 vtable |
| 不破坏 `power_manage_plugin` | 完全不引用该 plugin（QMR 才用） |
| 所有 hook 必须 `TAI_NEXT` 下传 | 只有 1 个 hook（`+0x1006` 的 `bl` 目标），先 `TAI_NEXT` 再做事；返回值原样透传 |
| 与 QMP 同时 hook 同一地址 | taiHEN 允许；QMP 的 `TAI_NEXT` 是 `((tai_hook_user*)hook)->next ? next->func : hook->old`，我们自己实现等价宏 ⇒ 任一加载顺序都能串成链。**注意**：我们**不**像 QMP 那样 `taiInjectAbs` 改 `+0x44E`/`+0x186`，所以不会与其注入点竞争 |
| 与 PSVshellPlus (`PSVshellPlus_Shell.suprx`) 共存 | 它改的是壳层菜单/状态栏层（不同的 hook 点），我们不碰 `SceShell` 其它函数、不改全局状态、不改音量/亮度控件属性；只新增一个 Box 子项 |
| 对方未加载 | 我们的代码不依赖任何第三方 plugin 是否在场 |
| 唯一 widget ID 冲突 | 所有 ID 用 `vqmbt_` 前缀 + 经 `Resource::Element::GetHashById` 的哈希值（`MODULE_NAME` 机制保留） |

---

## 7. 多语言

* 读取：`sceRegMgrUtilityGetInt(0x37502, &lang)`（0..19，QMP 同款；`1`=English，`0`=日本語，
  `10`=繁體中文，`11`=简体中文）。
* 文案表：20 槽 `const wchar_t *`，索引与系统一致；未覆盖语种回落 English。
* 实施时提供：**zh-Hans、zh-Hant、ja、en** 四种完整文案（其余英文），字段包括：
  `title`、`status_disconnected`、`status_connected_one`、`status_connected_many`、
  `status_bt_off`、`status_paired_only`、`btn_connect_all`、`btn_connecting`、`status_connecting_progress`。
* 语言变更（`EV_SYSTEM_LOCALE_CHANGED` 在 PAF 侧可见）在下次打开快速菜单时生效即可（简单可靠）。

---

## 8. 构建与 CI 改造

### 8.1 CMake 层

```cmake
project(vitaQmBTLite VERSION 2.0.0 LANGUAGES C CXX)
set(CMAKE_C_STANDARD 23) ; set(CMAKE_CXX_STANDARD 11) ; set(CMAKE_CXX_EXTENSIONS OFF)

# third_party/paf/CMakeLists.txt
#   FetchContent_Declare(scepaf_re GIT_REPOSITORY GrapheneCt/ScePaf-RE GIT_TAG b76d6ae...)
#   PATCH_COMMAND patch -p2 -s < patches/vitasdk.patch
#   add_custom_command: emd2yml(host) -> ScePaf.yml -> vita-libs-gen -> make -> libScePaf_stub_weak.a
#   add_library(ScePaf_stub_weak STATIC IMPORTED)
#   target 形状：paf::paf_component（INTERFACE: include dirs + 编译选项 + 依赖 stub）
# 三条硬性编译选项（已实测必需）：
#   -fshort-wchar -fno-exceptions -fno-rtti "-D__declspec(x)=" -include limits
#   -Wall 保持；对 3rd-party 头使用 SYSTEM 以免 -Werror 类 lint 噪声
```

### 8.2 RCO 规则

```cmake
# host 侧工具，CI 首次构建后缓存
FetchContent_Declare(psp2cxml_tool GIT_REPOSITORY Princess-of-Sleeping/psp2cxml-tool GIT_TAG <pinned>)
add_custom_command(OUTPUT vqmbt_ui.rco
  COMMAND psp2cxml-tool vqmbt_ui.xml
  DEPENDS resource/vqmbt_ui.xml resource/texture/bt.png)
```

### 8.3 `.github/workflows/ci.yml` 增量

```yaml
- name: Install build tools        # g++ (emd2yml / psp2cxml-tool host 编译)
- name: Cache paf component        # key: hashFiles('third_party/paf/**')
  uses: actions/cache@v5          # path: build-*/paf/
- name: Build                       # make build（内部自动完成 paf + rco + 两个模块）
- name: Test                        # 纯逻辑单测（不再需要 QMR）
- name: Lint
- name: Upload release artifact
  with: path: |
          build-release/module_*/*.s?prx
          build-release/module_user/*.rco
```

`make` 目标相应增加一步把 `.rco` 拷到 `build-*/module_user/`；`deploy` 目标改为上传 3 个文件到 `ur0:tai/`。

---

## 9. 测试策略（不依赖实机也能覆盖的部分）

| 层 | 方式 |
|---|---|
| `connect_queue` 决策逻辑 | 抽出不依赖内核的纯函数（`cq_plan(devices[], n) -> 候选表`、`cq_on_result()` 状态迁移），fff mock `ksceBt*` ⇒ 现有 `tests/module_kernel` 框架 |
| `ui_state`（状态→文案/按钮可用性） | 纯 C 单测：蓝牙关/0 台/1 台/N 台/队列中/队列完成，断言 `i18n key + 参数 + enabled` |
| `i18n` | 断言 20 槽全部非 NULL、zh/ja/en 关键字符串存在 |
| 构建 | CI 的两个平台（ubuntu + macOS）都跑，macOS 顺带验证 emd2yml/psp2cxml-tool 的 host 可移植性 |

实机验证由你侧进行；本插件带 `ur0:data/vitaQmBTLite/logs/*.log` 诊断日志（复用现有 logfile），
Debug 构建会 dump：`quick_menu_init` 地址、Box 子项 `(index, id, typeName, size)` 全表、splice 结果、
每次 hook/事件的时间线 ⇒ 若亮度滑块识别或位置不对，改一次配置即可迭代，不用重编固件偏移。

---

## 10. 需要你确认的决定（Q1–Q6）

**Q1｜`.rco` 额外产物是否可接受？**
建议：接受（3 个文件，原生外观的唯一可靠方案）。
备选：零额外文件 ⇒ 只能退回"用 `impose_plugin` 的未公开 style ID 猜"，我无法在无实机情况下保证外观与稳定性。

**Q2｜rco 放哪、能否接受"首次运行自己写文件"？**
建议：`ur0:tai/vitaQmBTLite_ui.rco`，随插件一起部署（不写盘、不 split）。
备选：把 rco 用 `.incbin` 嵌进 suprx，首次运行写到 `ur0:data/vitaQmBTLite/ui.rco` 再加载（单文件部署，但多一次写盘逻辑）。

**Q3｜`third_party/paf` 的获取方式？**
建议：`FetchContent` 固定 commit + 仓库内保存 patch + 仓库内 vendored `emd2yml`（约 300 行，GPL-3 与主仓库一致）；
CI 缓存生成的 stub。✔ 已实测可编译。
备选：把 1.6 MB ScePaf-RE 头 + stub 直接 vendored 进仓库（完全离线，但仓库膨胀且 ScePaf-RE 无 LICENSE 声明）。

**Q4｜插入位置的兜底策略？**
建议：默认"亮度滑块之前"（DFS 找 `progressbar_touch/slidebar` 型控件 + 子表 splice），失败则落到 Box 末尾并写日志；
配置文件 `config.txt` 提供 `row_position=before_brightness|end`。
备选：直接固定在末尾（实现最稳，但可能落在亮度滑块下方，不完全符合 UI 需求）。

**Q5｜已连接设备展示细节**

* 已连接 1 台：`已连接：<名称>`；
* 已连接 N 台：`已连接：<名称A> (+N)`（N = 台数-1），名称超过 24 字符截断加 `…`；
* 未连接但有配对设备：`未连接（3 台已配对）`；
* 未连接且无配对：`未连接`。
请确认文案措辞是否符合期望（我会按此写 4 种语言）。

**Q6｜按钮行为边界**

1. 点击后是否要求"仅在蓝牙开启时"可用 ⇒ 按需求：是（关时置灰 + 拦截）。
2. 队列运行中按钮是否显示"连接中…"⇒ 按需求：是。
3. 队列完成后是否需要 Toast/提示 ⇒ 建议：**不加**（保持极简，仅状态文本变绿/更新）。
4. 是否允许点击时"断开当前已连接设备再连别台"⇒ 建议：**不允许**（只连接未连接的，已连接的跳过）。

---

## 11. 实施顺序（确认后执行）

1. 删除 QMR 相关文件与引用；`include/`、`module_kernel` 保持可编译（先保证 CI 绿灯）。
2. `third_party/paf` + `cmake` 改造 + 一个只 `#include <paf.h>` 的最大 `module_user` 骨架 → **推 CI，验证 stub 生成与链接**。
3. 内核侧：`vqmbt.h` v2 + `connect_queue.c` + 事件扩展 + host 单测。
4. 用户侧纯逻辑：`i18n.c` + `ui_state.c` + 单测。
5. 用户侧 ScePaf：`sce_shell.c`（hook 表）+ `quickmenu_row.cpp` + rco 资源 + 诊断日志。
6. CI 产物/文档/README/CHANGELOG 更新，打 tag 前做一次 Debug 构建供你实机验证（log 驱动迭代）。

---

## 12. 实施结果与设计差异（as-built）

实施过程中相对设计稿的调整，均已在本机 Debian 构建机验证（VitaSDK + clang 22 + cmake 3.31）：

| 项目 | 设计稿 | 实际实现 | 原因 |
|---|---|---|---|
| emd2yml | vendored C++ 工具 | `third_party/paf/tools/emd2yml.py` | host 工具无法在 Vita 交叉工具链工程里直接编译（会被 arm-vita-eabi-g++ 编译）；Python 版与上游 C++ 输出**逐条一致**（4301 条、170 条 `# wrong name` 完全相同） |
| ScePaf 头 | 仅 patch | patch + `overrides/` 目录 | 除 patch 外还需替换 `paf/std/map`、`paf/math/math.h`、`psp2/paf.h`，并强制包含 `paf_prelude.h`（补 `va_list` / `std::numeric_limits`） |
| 资源文件 | `vitaQmBTLite_ui.rco` | `vitaQmBTLite.rco` | 按你的要求统一命名，放在 `ur0:tai/` |
| rco 生成 | CI 内用 psp2cxml-tool | 提交生成好的 rco，`make rco` 可重新生成 | 避免 CI 再引入一个 host 工具与网络依赖；XML 仍是唯一真源 |
| 日志 | `ux0:data/vitaQmBTLite.log` | 同 | 双构建：Release 完全编译掉，Debug 写该文件 |
| 文案 | 20 槽表 | 实现 en / ja / zh-Hans / zh-Hant，其余回落英文 | 与确认的 Q5 一致 |
| 亮度滑块定位 | 按 `bl` 偏移 | 运行时 DFS 找 `*slidebar*` / `*progressbar*` 子控件 + 子链表重排 | 无法在无实机条件下确定亮度滑块的创建函数偏移；子链表重排同时兼容 Box 自动排版 |

### 12.1 仍需实机确认的一点

`ui::Box` 的子链表顺序即视觉顺序（由 ScePaf-RE 的 `Box::UpdateLayoutSize*` / `AdjustChildrenSize` 佐证），
所以"插在亮度滑杆前"靠的是把行节点重排到滑杆节点之前。Debug 构建会在日志里打印
`Quick Menu box has N children: [i] type=... id=0x...` 与 `Row inserted in front of the brightness slidebar`：

* 若日志出现 `No slidebar found`，说明该固件的滑块类型名不在 `slidebar` / `progressbar` 里，
  改 `quickmenu_row.cpp` 的 `is_slider()` 关键字即可（一次迭代）；
* 若行出现在滑杆之后，日志会给出 `Child list layout mismatch`，说明子链表布局与 ScePaf-RE 头文件不符，
  此时行仍会追加在末尾（功能不受影响，只是位置需要调整）。
