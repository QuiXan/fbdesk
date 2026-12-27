# fbdesk

> 本项目由 **DeepSeek（AI 编程助手）** 创建，代码、测试、文档和截图均由 AI 生成。
> GitHub 仓库：<https://github.com/QuiXan/fbdesk>

一个直接写 Linux framebuffer 的极简“桌面”，面向手机、开发板和仅剩
fbdev/evdev 的环境。它不依赖 X11、Wayland、DRM、libinput、字体或图标
资源，所有界面、终端模拟器、屏幕键盘和触摸处理都在一个静态二进制里。

目标场景是 Android 厂商内核（`huawei,ts_kit` 与 `mtk-tpd`）以及提供
`/dev/fb0` 的主线内核。

## 构建

需要 `aarch64-linux-gnu-gcc`；`menuconfig` 还需要 Python 3 的 curses（标准库）。
项目用根目录的 `.config` 描述构建：默认 **musl + 静态链接**。

```sh
make menuconfig      # libc / static / apps / 中文语言包 / 编译期默认设置
make                 # 按 .config 生成 ./fbdesk（中文语言包默认开启，约 514 KiB）
make musl            # 强制静态 musl 构建
make sim             # x86 模拟器 ./sim（需要 host cc）
make test            # 触摸映射/protocol A/B + 终端解析器单元测试
./fbdesk --scan-input   # 在目标机上列出所有 input event 节点（诊断）
```

`make menuconfig` 的顶层项目：

- `configs`：写入二进制默认值的设置（熄屏时间、锁屏、栏高、状态栏边距和默认强调色）。
- `apps`：终端和键盘的编译开关；终端关闭后主页不再出现终端图标，键盘关闭后终端仍保留但没有屏幕键盘。
- `lang-zh-cn`：中文语言包（`src/lang-zh_cn.c` + GB2312 16×16 字库）的编译开关，默认开启。关闭后不编译字库/翻译，设置页不显示 `语言` 卡片，非 ASCII SSID 回退为 `?`。
- `libc`：`glibc` / `musl` 二选一，默认 `musl`。
- `static`：是否静态链接。
- `save and exit`。

`.config` 同时被 Makefile 使用，并生成 `src/build_config.h`。仓库里预编译的
`fbdesk` 按默认 `.config`（musl 静态）构建。musl 构建会把 Debian 的 arm64
`musl`/`musl-dev` 两个 `.deb` 下载到 `.musl-cache` 并解压到 `.musl-sysroot`，
不需要 root，也不会安装到系统；默认镜像源是 `mirrors.sustech.edu.cn`，可用
环境变量覆盖：

```sh
DEBIAN_MIRROR=https://deb.debian.org/debian MUSL_VERSION=1.2.6-2 make musl
```

关闭 `static` 会生成动态链接的可执行文件：glibc 动态版依赖目标机的 glibc
和动态加载器，musl 动态版依赖目标机的 `/lib/ld-musl-aarch64.so.1`。

## 效果图

![lock](docs/screenshots/lock.png)
![home](docs/screenshots/home.png)
![home pressed](docs/screenshots/home-pressed.png)
![home landscape](docs/screenshots/home-landscape.png)
![term](docs/screenshots/term.png)
![term symbols](docs/screenshots/term-symbols.png)
![term tabs](docs/screenshots/term-tabs.png)
![tab close confirmation](docs/screenshots/tab-close-confirm.png)
![setting](docs/screenshots/settings.png)
![wifi](docs/screenshots/wifi.png)
![wifi scroll](docs/screenshots/wifi-scroll.png)
![wifi password](docs/screenshots/wifi-password.png)
![wifi hidden](docs/screenshots/wifi-hidden.png)
![display settings](docs/screenshots/settings-display.png)
![system settings](docs/screenshots/settings-system.png)
![calibrated home](docs/screenshots/home-calibrated.png)
![calibration](docs/screenshots/calibration-done.png)
![power menu](docs/screenshots/power-menu.png)
![power menu on lock screen](docs/screenshots/power-menu-lock.png)
![term scrollbar](docs/screenshots/term-scroll.png)
![real framebuffer](docs/screenshots/real-fb-1280x800.png)

（界面截图由 x86 模拟器生成，展示中文语言包；状态栏中的电池是模拟值。
终端截图和最后一张 real-fb 旧截图仍为英文；最后一张是真实 Linux framebuffer 的输出。）

## 特性

- 直接映射 `/dev/fb0` 或 `/dev/graphics/fb0`，支持 16/24/32bpp 和任意
  RGB 位域（BGRA8888、RGBA8888、RGB565、BGR24 等），不依赖 `fb_write`，
  用一块后台缓冲绘制后一次性拷贝到 framebuffer，避免闪烁和撕裂。
- 自动扫描 `/dev/input/event*` 找触摸屏：
  - 支持 evdev MT protocol B（`ABS_MT_SLOT`）和 protocol A
    （`SYN_MT_REPORT`），也支持只有 `ABS_X/ABS_Y + BTN_TOUCH` 的单点触摸。
  - 根据 `INPUT_PROP_DIRECT`、设备名关键字、`BTN_TOUCH`、MT 能力打分，
    跳过鼠标、触摸板和传感器。可用 `--touch` 强制指定节点。
  - 自动做 X/Y 交换：比较触摸 ABS 范围的长宽比和屏幕长宽比，谁更接近就
    用哪种映射。`--swap` / `--no-swap` 可覆盖。
  - 镜像（flip）无法从范围猜出，用 `--flip-x` / `--flip-y` 校正。
- 锁屏：显示大号秒级时间和底部解锁滑条（中文界面为“向右滑动解锁”）。
  **按住滑块头**向右拖，滑块 1:1 跟随手指，拖到接近右端（进度 ≥ 85%）
  松手解锁；拖不够会回弹。其他位置的滑动不响应。`--no-lock` 可跳过启动
  锁屏。
- 空闲策略：设置页可选熄屏时间（默认 **1 分钟**），挡位 `30s`、`1m`、
  `3m`、`5m`、`10m`、`30m`、`永不`。到达设定时间就熄屏；熄屏前 **10 秒**
  会先把亮度降到最大亮度的约 **10%**；启用锁屏页时还会先回到锁屏（例如
  1 分钟挡位在第 50 秒执行）。`永不` 关闭自动锁屏/变暗/熄屏。熄屏后需要
  **500ms 内双击**亮屏（第一次轻点只预备，拖动不算；亮屏恢复亮度，并按
  `lock_screen` 开关决定进入锁屏或回到熄屏前的页面，不会误触解锁）。
  触发预熄屏后任意触摸会先恢复亮度并继续正常操作。
  空闲计时由触摸 DOWN/MOVE/UP 重置，终端输出不会重置。
- 背光保护：熄屏会把背光写成 0、预熄屏会写约 10%。正常退出会恢复熄屏前
  亮度；下次启动若发现背光为 0 会自动设为 60%（`--brightness` 可覆盖），
  避免“程序在跑但屏幕全黑”。
- 显示管线停用：熄屏时除关背光外，还会对 `/dev/fb0` 执行 `FBIOBLANK`
  的 `FB_BLANK_POWERDOWN`，不只是把背光调暗；唤醒时 `FB_BLANK_UNBLANK`
  并全量重绘。华为 Kirin710 的 `hisi_fb` 实现了 `fb_blank`；Hermes 实际
  使用的 MTK `mt6795/videox/mtkfb.c` 没有 `fb_blank`，但提供
  `MTKFB_POWEROFF` / `MTKFB_POWERON` 私有 ioctl。MTK 私有断电默认不启用，
  只有显式传入 `--mtk-fb-blank` 才启用；0.35 起在 `MTKFB_POWERON` 后延迟
  约 200ms，再提交第一帧并最后恢复背光，MTK 上完全断显后双击和电源键都能
  唤醒。标准
  `FBIOBLANK` 失败且没有启用 MTK 回退时，退回纯背光方案。华为 `hisi_fb`
  在 `FBIOBLANK` 后会把 `bl_updated` 清 0，必须靠一次 `pan_display` 的
  `bl_update` 路径重新应用背光；fbdesk 对 hisi 也每帧 pan，并在 unblank
  后重写亮度，否则会出现“背光已恢复但面板全黑”。MTK 私有 `MTKFB_POWERON`
  后还会先等待约 200ms 再提交第一帧，最后才恢复背光；这对应 Android 的
  HWC 图层恢复 + lights HAL 背光时序。
- 电源键：自动寻找带 `KEY_POWER` 的 evdev（华为通常是 `hisi_on`），默认
  `EVIOCGRAB` 独占；**松开**电源键时才切换熄屏/亮屏（按下不动作，避免
  长按/抖动误触发）。熄屏后不再依赖触摸唤醒，按一下实体电源键即可恢复并
  回到锁屏；也可以用它主动熄屏。可用 `--power-key PATH`
  指定设备，或用 `--no-power-key` 关闭。双击亮屏仍然保留。
- 顶部状态栏：桌面/终端/设置页显示时间（带秒）、IP 和电池；**锁屏时**
  只保留电池，时间和 IP 隐藏。状态栏、应用标题栏和终端标签栏共用同一高度
  （默认屏幕高度的 7%，可在设置页调整）。电池从
  `/sys/class/power_supply/*` 读取（优先 `battery/capacity`，否则用
  `charge_now/full` 或 `energy_now/full`）；没有电池时显示 `AC`。
- 顶部栏高度：设置页的 `bar height` 滑块把状态栏、应用标题栏和终端标签栏
  的高度统一设为屏幕高度的 4%–10%（默认 7%），三段栏高度一致；
  `-`/`+` 按 1% 微调，结果保存到配置的 `bar_height` 字段。
- 状态栏左右边距：设置页 `display` 页的 `status margin` 卡片把左右边距
  分开设置。顺序是 `-`、`+`、双滑块、`-`、`+`：左侧两个按钮调整左边距，
  右侧两个按钮调整右边距；滑块有两个手柄，按下时自动选择距离更近的一侧，
  按在右边就拖右边距，按在左边就拖左边距。每侧范围 0%–15%，默认 0%，
  只影响状态栏内容，标题栏和终端标签栏不缩进；用于适配挖孔/圆角/刘海屏。
  结果保存到配置 `status_margin_left` / `status_margin_right`。
- 电源菜单：点击状态栏右侧的电池图标（或百分比）弹出四项：
  `lock`（锁屏）、`screen off`（熄屏）、`reboot`（重启）、`power off`
  （关机）；四个按钮是 2×2 正方形，带圆角和底色。传入 `--stop-android`
  时额外显示一个全宽 `exit`（退出）按钮，按下直接退出并恢复
  SurfaceFlinger。没有 `--stop-android` 时不显示退出按钮。重启和关机
  需要再点一次 `confirm`，
  并且菜单/确认框**没有自动超时**（期间不触发预熄屏、自动锁屏或熄屏）；
  点面板外或 `cancel` 关闭。已经在锁屏页时，`lock` 按钮变灰且不可点；
  关闭“锁屏页”总开关后 `lock` 也变灰。固件不支持直接重启时会尝试
  `/system/bin/reboot`、`/sbin/reboot` 等。
- 设置页提供 **`lock screen` 开关**：关闭后启动直接进主页，空闲超时不会
  进入锁屏页（会变暗/熄屏），熄屏后双击唤醒回到熄屏前的页面；电源菜单的
  `lock` 也被禁用。该开关会保存到配置的 `lock_screen` 字段。
- 熄屏省电：熄屏后停止 framebuffer 绘制、光标闪烁、网络/电池刷新和 pty
  读取，主循环 poll 间隔为 1 秒；程序持有 `fbdesk` wake_lock，因此系统
  不会真正进入深度 suspend。
- 主页图标由应用注册表生成：竖屏固定 3 列，横屏固定 4 列；最后一行从左
  向右排列，不为不满的最后一行单独居中。禁用的 app 不进入注册表，剩余图标
  按顺序前移；键盘是输入组件，不占桌面图标。按下/按住时用白色外描边高亮，
  松手确定；滑到另一个图标再松手会改选。按下态只重绘受影响的图标区域，
  主页渐变只绘制 clip 内的行，不增加常驻定时器或全屏刷新。
- 字体与缩放：状态栏字号为 `u`（1080 宽下 3 倍，约 48px 高），与应用
  标题栏、键盘键帽、设置页标签和 `system` 诊断信息一致；终端正文使用
  `u-1`，保留更多显示行数。设置页过长的诊断行按空格自动换行。
- 键盘布局：
  - 顶部一行：`esc`、`tab`、`home`、`end`、四个方向键；
  - 第一页：数字行、qwerty 行、asdf 行，末行以 `shift` 开头、以 `del`
    结尾；底行是 `ctrl`、`?123`、`alt`、空格、`.`、`/`、`enter`；
  - 第二页：`f1`~`f12` 行；`tab` 在顶部；`del` 位于倒二行最右端，与第一页
    对齐；符号行保留 `?`；底行是 `ctrl`、`abc`、`alt`、空格、`enter`；
  - `alt` 是粘滞键，和 Shift/Ctrl 一样按一次作用于下一个键；会先发送
    ESC 前缀。`f1`~`f12` 发送标准 xterm 序列（F1-F4 为 ESC O P/Q/R/S）。
  - 屏幕键盘在 `keyboard.c` 中独立实现，终端通过回调接收按键字节，键盘本身
    不直接依赖 pty；可在 `make menuconfig` 的 apps 中单独关闭。
- 滑块：锁屏和设置亮度共用一个扁平外观：圆角长条 + 与条同高的圆角方形
  滑块头；锁屏滑块头在左边，设置亮度滑块头随亮度移动。亮度两个按钮为
  正方形，边长等于滑块厚度（`24*u`），每按一次亮度原始值变化 1。锁屏
  需要从滑块头起拖，≥85% 解锁。
- 按钮松手触发：键盘、主页图标、标题栏 `< back`/`hide|kb`、亮度 `-`/`+`、
  `bar height` 的 `-`/`+`、`lock screen` 开关、电池图标、电源菜单按钮，
  以及终端标签栏里的标签、`x` 和 `+` 都在**手指松开**时才生效；按下只
  高亮。键盘可以在按住时滑到另一个键再松手，以松手位置为准；主页图标、
  亮度 `-`/`+`、电源菜单选项也支持滑动改选。滑杆和锁屏滑块保持按下即
  开始拖动、松手结算。
- 亮度显示：设置页显示原始值 `当前/最大值`（例如 `150/255`，最大值从
  `max_brightness` 动态读取，最小有效值 1）；滑块和按钮都按原始值 1 步进。
  `--brightness N` 命令行参数按 1..100 的百分比解释。
- 设置页的 “screen off” 是 7 挡分段滑块：`30s`、`1m`、`3m`、`5m`、
  `10m`、`30m`、`never`；可以点挡位或左右拖动，挡位吸附。
- 配置保存：当前保存以下字段到第一个可用配置文件
  （`FBDESK_CONFIG`、`$HOME/.config/fbdesk.conf`、
  `/root/.config/fbdesk.conf`、`/data/local/tmp/fbdesk.conf`、
  `/tmp/fbdesk.conf`）：
  - `touch_area`：校准出的可触摸矩形；
  - `brightness`：原始背光值（不是百分比）；
  - `off_timeout`：熄屏时间秒数（0 表示永不）；
  - `lock_screen`：是否启用锁屏页（1 启用，0 关闭）；
  - `double_tap_wake`：是否允许熄屏后双击亮屏（1 启用，0 关闭）；
  - `bar_height`：顶部栏高度百分比（4–10）；
  - `status_margin_left` / `status_margin_right`：状态栏左右内边距百分比（0–15）；
  - `theme_accent`：强调色（`0xRRGGBB`，也可写 `#RRGGBB`）；
  - `wifi_backend`：WiFi 后端（0 = `wpa_cli`，1 = `iwctl`）；
  - `language`：界面语言（0 = English，1 = 简体中文）。
  - 当前本地 Linux（local-8）实际使用 `/root/.config/fbdesk.conf`；Android
    （nova 5i，adb/root 启动）实际使用 `/data/local/tmp/fbdesk.conf`。
  设置里改亮度、熄屏时间、栏高或状态栏边距、完成校准都会保留其它字段；启动时自动加载，
  但 `--brightness` 命令行选项优先于配置里的亮度。
- UI 缩放基准 `u` 使用四舍五入：校准后的可用区域往往只比整屏窄几个像素，
  仍按同一档字号渲染。主页按竖屏 3 列、横屏 4 列的自适应网格布局，必要时
  缩小图标边长；进程名保持 `fbdesk`，`killall fbdesk` 可以清理干净。
- 触摸区域校准：点主页的 `calib`，程序会以**整块物理屏幕**进入校准界面，
  提示画一个大的“十”：
  - 先从左边缘横拖到右边缘，松手；
  - 再从最上方竖拖到能摸到的最下方（进入死区后线会自动停），松手。
  - 两条笔画分别达到屏宽 70% / 屏高 35% 后，取所有触摸点的包围盒作为新的
    可触摸矩形；显示 `Calibrated: WxH at (x,y)` 约 0.9 秒后保存，并在当前
    进程内按新区域重新布局（不重启进程）。终端标签、pty 会话和正在运行的
    程序会保留，屏幕回到主页。不可触摸区域会被涂黑，不绘制内容。
  - 校准结果存到 `$FBDESK_CONFIG`，否则 `$HOME/.config/fbdesk.conf`、
    `/root/.config/fbdesk.conf`、`/data/local/tmp/fbdesk.conf` 中第一个可写
    路径。桌面启动时自动加载。
  - 也可以命令行直接 `fbdesk --calibrate`；`fbdesk --reset-touch-area` 会删除
    保存的校准并恢复整屏。触摸事件按物理屏幕映射，再减去校准区域偏移；
    区域外按下会被忽略，拖动到区域外会夹到边缘。
- 正常退出（信号、`timeout`、`kill` 等）时，在关闭 framebuffer 前把整屏
  写成不透明纯黑并执行一次 pan，因此面板不会停在最后一帧桌面/锁屏画面。
  `SIGKILL` 无法捕获，这种情况不会清屏。
- 局部刷新：UI 维护一个 dirty rectangle，带裁剪地只重绘该区域，并只把这
  一块从后台缓冲拷到 `/dev/fb0`。锁屏拖动时只重画滑条，终端输出只重画
  文本区，状态栏变化只刷状态栏；主循环按约 60fps 上限（最小间隔 16ms）
  合并连续事件。MTK 上每次 present 会 pan 一次（这是驱动要求），但绘制
  和拷贝的像素量大幅减少。
- 终端：
  - 打开时自动弹出屏幕键盘，可点右上角 `hide`/`kb` 收起或展开。
  - 终端子进程启动时切换到 `$HOME`；未设置 `HOME` 时 root 使用 `/`，
    普通用户使用 `/tmp`。
  - 多标签：标题栏下方是标签栏，右侧 `+` 新建标签（最多 5 个），每个标签
    右侧 `x` 关闭。关闭时有前台程序或子进程的标签会先弹出确认框；后台
    标签的 pty 输出也会继续读取，切换标签保留各自的屏幕和回滚历史。
  - 真实 pty + shell（`/bin/sh`，没有则 `/system/bin/sh`；可用环境变量
    `FBDESK_SHELL` 覆盖），支持管道、重定向、Ctrl-C 等正常终端操作。
  - 底部的 `?123`/`abc` 键用于切换数字/符号页。
  - 每一页只有一个 `enter`。
  - Shift 和 Ctrl 是一次性粘滞键。
  - 终端光标以约 500ms 间隔闪烁；有键盘输入或终端输出时立即恢复显示并
    重新计时。
  - 在终端文字区域**向下拖动**（手指往下）查看更早的 256 行回滚历史，
    向上拖回到底部。右侧滚动条**只在离开底部（查看历史）时出现**，
    加粗到 `8*u`，可以直接按住滚动条快速拖动；回到最底部后自动隐藏。
  - 内置精简 VT100/xterm 解析：光标移动、擦除、滚动区域、换行、插入/
    删除、SGR 16 色、256 色和 24 位色（映射到 16 色）等。
  - shell 退出后显示提示，按 Enter 重新启动。
- 设置：
  - 第一层是六个带边框的卡片：`wifi`、`display`、`language`（编译入中文语言包时
    才出现）、`lock screen`（整行开关）、`double tap wake`（独立开关）和
    `system`；`wifi`/`display`/`system`
    进入第二层，左上角返回逐级返回。`language` 卡片显示当前语言
    （`English` / `中文`，默认 English），点击在英语和简体中文间切换，结果写入
    `language`（0 = English，1 = 简体中文）。
  - `double tap wake` 是独立开关，写入 `double_tap_wake`；关闭后熄屏时触摸不会
    唤醒屏幕，只能按电源键唤醒。它不影响电源键和电源菜单。
  - `wifi` 卡片右侧显示当前 SSID 和 WiFi 开关；点开关只切换开关，点卡片其余
    位置进入 `wifi` 页。支持 `wpa_cli`、`iwctl` 两个后端，未配置时自动选择
    第一个可用后端，选择结果写入 `wifi_backend`。外部命令都有超时（状态
    400ms、扫描 2s），Android 上厂商 `wpa_cli` 连接不上可用控制接口时会
    自动禁用该后端，避免进入设置页时卡住界面。fbdesk 会把 Android
    `/data/misc/apexdata/com.android.wifi/WifiConfigStore.xml` 中已保存的
    WPA2/WPA3 PSK 网络同步到 wpa_supplicant，并优先选择
    `IsMostRecentlyConnected` 网络，因此启动或重新打开 WiFi 后会自动连接。
  - 已保存网络短按直接使用已有密码连接；长按约 600ms 达到阈值时立即进入
    密码页（不等松开），用于修改密码。未保存的加密网络短按仍会要求输入密码；长按修改密码只更新
    wpa_supplicant 的已保存网络，不直接改写 Android 的 WifiConfigStore.xml。
  - `wifi` 页顶部有两个后端按钮和 WiFi 开关；`scan` 按钮左侧是 `hidden`
    （隐藏网络）按钮，下面列出扫描到的网络（较大字号 SSID、信号、开放/加密，
    当前连接带强调色边框）。条目超过可视行数时右侧显示可拖动的滚动滑块。
    点网络连接：开放网络直接连，加密网络弹出密码输入，复用独立屏幕键盘；
    按 `enter` 连接，`back` 取消。无可用后端或扫描失败时页面显示原因。
  - 点 `hidden` 进入隐藏网络页：可输入 SSID，选择 `open`/`wpa`，输入密码并
    连接；`wpa_cli` 会设置 `scan_ssid=1`，`iwctl` 使用 `connect-hidden`。
    隐藏网络为开放网络时不显示密码框。
  - 连接已有网络时复用 `wpa_supplicant` 中已有的 network id，不重复添加；
    只有新增网络、切换安全类型或隐藏网络需要设置 `scan_ssid` 时才写
    `wpa_supplicant.conf`，避免反复重写配置文件。
  - `display` 页把亮度、`screen off`、`bar height`、`status margin` 和
    `accent` 分成五张独立的带边框卡片。`accent` 可在 blue、green、violet、
    amber 间切换，结果写入 `theme_accent`；配置文件也可用 `0xRRGGBB`
    （或 `#RRGGBB`）指定自定义强调色。
  - `system` 页把显示、触摸、电池、背光、网络等诊断信息放进一张带边框
    卡片。
  - 亮度 `-` / `+` 按原始值 1 步进，滑块可拖动；最小保留 1，避免纯触摸
    下把屏幕调到全黑无法恢复。
  - `bar height` 同样带 `-`/`+` 和滑块，控制三条顶部栏共用的高度。
  - `status margin` 使用左右各一组 `-`/`+` 和带两个手柄的滑块；按下位置
    离哪一侧更近就调整哪一侧的边距。
  - 公共控件（标题栏、卡片、按钮、开关、滑块、菜单按钮）在 `ui_kit.c`
    中实现，统一从 `theme.c` 的 `fb_theme` 调色板取色，供后续 app 复用。
- 默认写 `/sys/power/wake_lock` 防止 Android 在桌面上时自动灭屏，
  `--no-wake-lock` 可关闭。
- 静态链接、无运行时依赖。开启中文语言包时 musl arm64 版本约 514 KiB；
  关闭后约 258 KiB。glibc 静态版本约 1 MiB；也可以在 `menuconfig` 中关闭
  `static` 生成动态链接版。
- 可选中文界面：`src/lang-zh_cn.c` 提供翻译表，GB2312 16×16 点阵字库
  （`src/font_zh_cn.c`，GNU Unifont 子集）让设置页、主页、锁屏、电源菜单、
  校准页和 WiFi 列表显示中文；中文 SSID 直接按 UTF-8 绘制。字体覆盖 GB2312
  常见汉字和全角符号，超出范围的字符回退为 `?`。终端正文/按键标签暂未翻译。

## 运行

需要 root（打开 fb、evdev、背光、wake_lock 通常都要 root）。

```sh
# Android 原生环境示例
adb push fbdesk /data/local/tmp/fbdesk
adb shell su -c 'chmod 755 /data/local/tmp/fbdesk'
adb shell su -c 'TZ=Asia/Shanghai /data/local/tmp/fbdesk --grab'

# Linux chroot / 容器里绑定 /dev/fb0、/dev/input、/sys 后
TZ=Asia/Shanghai fbdesk --fb /dev/fb0 --grab
```

**不要和 Android SystemUI 同时画同一个 framebuffer**，否则会互相覆盖。
在 Android 上可以传 `--stop-android` 自动停止 SurfaceFlinger，退出时再
把它恢复；不需要额外停 `vendor.hwcomposer-2-2`、display HAL 或
displayengine HAL，它们可以保留运行。
`--grab` 会独占触摸节点（`EVIOCGRAB`），适合 Android 仍在运行输入服务
但桌面要接管触摸的情况；如果 Android 已经不读触摸，不加也可以。

常用选项：

```text
--fb PATH          指定 framebuffer（默认依次试 /dev/fb0、/dev/graphics/fb0）
--touch PATH       指定触摸节点（默认扫描 /dev/input/event*）
--grab             独占触摸节点
--swap / --no-swap 强制 / 禁止 X/Y 交换
--flip-x / --flip-y 镜像触摸轴
--no-touch         不启用触摸（只做显示测试）
--brightness N     启动时把背光设为 N%（1..100）
--scan-input       打印每个 /dev/input/event* 的名称、能力位、ABS 范围和
                   分类结果后退出（定位触摸节点用，不需要 fb0）
--debug-touch      把每个映射后的触摸事件和界面切换打到 stderr
--no-lock          启动时跳过锁屏，直接进主页
--calibrate        以整屏画“十”的方式重新校准可触摸区域，保存后重载桌面
--reset-touch-area 删除已保存的触摸区域校准，恢复使用整个面板
--no-wake-lock     不申请 wake_lock
--stop-android     启动前停 SurfaceFlinger，退出时恢复（只记录原本
                   running 的服务；Android only）
--daemon, -d       后台运行；标准输入/输出/错误重定向到 /dev/null
--mtk-fb-blank     启用 MTK 私有显示断电（0.35 起带延迟恢复，默认关闭）
--power-key PATH   指定电源键 evdev（默认自动扫描 KEY_POWER）
--no-power-key     不抢占/处理电源键
```

`Ctrl-C`、`SIGTERM` 或 `kill` 退出；退出时会恢复触摸 grab、释放
wake_lock、关闭 shell。时间来自 libc 的 `localtime`：在没有
`/etc/localtime` 的 Android 根命名空间里，用 `TZ=Asia/Shanghai` 之类
指定时区，否则会显示 UTC。

## 触摸自动更正的细节

1. 打开 `/dev/input/event*`，读取 `EVIOCGNAME`、`EVIOCGPROP`、
   `EVIOCGBIT` 和 `EVIOCGABS`。
2. 先按能力筛选，再按分数选最像触摸屏的节点。强制指定 `--touch` 时
   跳过筛选。
3. 把原始坐标按 `[min,max]` 归一化，再做交换/镜像，最后映射到屏幕像素。
4. 交换的自动判断使用菱形长宽比误差：

```text
不交换误差 = |x_range * screen_h - y_range * screen_w| / (x_range*screen_h + y_range*screen_w)
交换误差   = |y_range * screen_h - x_range * screen_w| / (...)
```

误差更小的一种胜出。比如屏幕 1080x2310、触摸 1080x2310 不交换；
触摸 2310x1080 则自动交换。两边长宽比接近时会保持不交换，避免误判。

已知目标内核的行为：

| 目标 | 触摸设备 | 协议 | 背光 | framebuffer |
|---|---|---|---|---|
| Kirin 710（如 nova 5i） | `huawei,ts_kit` | protocol A，无 slot，`input_mt_sync` | `/sys/class/leds/lcd_backlight0/brightness` | `/dev/fb0`（hisifb0，BGRA8888） |
| 小米 MTK 设备（如 Redmi Note 2） | `mtk-tpd` | 取决于触摸 IC：有 `ABS_MT_SLOT` 走 B，否则 A | `/sys/class/leds/lcd-backlight/brightness` 或 `/sys/class/backlight/*` | `/dev/fb0`（MTK_FB，1080x1920） |
| 主线内核 | evdev 触摸屏 | A 或 B | `/sys/class/backlight/*` 或 `leds/*backlight*` | 需要 `/dev/fb0`（simpledrm、DRM fbdev 模拟或原生 fbdev） |

> 主线内核注意：**当前只有 fbdev 后端**。如果主线内核只提供
> `/dev/dri/card0` 且没有 `CONFIG_DRM_FBDEV_EMULATION`，则还需要一个
> DRM/KMS 后端，见下面的扩展建议。

## 设备节点与常见问题

- 没有 `/dev/fb0`：试 `--fb /dev/graphics/fb0`；Android 上可能是容器里没有
  绑定 `/dev/fb0`。`ls -l /sys/class/graphics/` 可看实际 fb 名称。
- `FBIOGET_VSCREENINFO` 失败或 `bpp` 不在 16/24/32：看内核
  `CONFIG_FB` / 驱动配置。
- 找不到触摸：先运行 `fbdesk --scan-input`。它会列出每个
  `/dev/input/event*` 的打开结果、`name`、`EV/ABS/PROP`、`BTN_TOUCH`、
  `keyword`、`classify`（CANDIDATE 还是 rejected）以及 ABS 范围。例如一台
  MTK 设备上的触摸节点可能是 `/dev/input/event2`、`name=mtk-tpd`、
  `PROP=POINTER|DIRECT`、`MT_X min=0 max=1080`、`MT_Y min=0 max=1920`，
  分类为 `CANDIDATE`。如果是权限不足，`open failed` 会直接显示原因；也
  可以看 `dmesg | grep -i -E 'input|touch|tpd'`，再
  `--touch /dev/input/eventN`。
- 较早的 3.10 内核的 `EVIOCGNAME` / `EVIOCGBIT` 成功时返回的是拷贝的字节数
  而不是 0；fbdesk 按“只有负返回值才是错误”处理，避免把 evdev 节点误判为
  ioctl error。
- 点击有触摸日志但画面不切换（MTK）：`mtkfb` 会忽略启动后的第一次
  `FBIOPAN_DISPLAY`，并且需要 pan 才触发显示管线。fbdesk 对 id 含 `mtk` 的
  framebuffer 每次 present 后都 pan；其他厂商驱动如果也只在 pan 时刷新，
  可用 `FBDESK_PAN_EACH=1 fbdesk` 强制每帧 pan。
- 触摸方向反了：先试 `--flip-x`、`--flip-y`；如果 X/Y 方向整体转了 90°
  但自动判断没换，用 `--swap`。启动日志里的 `touch` 行和 `--scan-input`
  会显示设备名、原始范围和当前采用的交换/镜像。
- 终端打不开：确认 `/dev/ptmx` 和 `/dev/pts` 已挂载。Android 原生系统
  默认有；chroot 需要 `mount -t devpts devpts /dev/pts`。
- 屏幕会自动熄灭：确认以 root 运行、`/sys/power/wake_lock` 可写；有些
  Android 内核还需要停掉 system_server 的 PowerManager 或改
  `settings put system screen_off_timeout 2147483647`。
- 亮度 `n/a`：没有找到可写的 backlight/leds 节点。用
  `ls /sys/class/backlight /sys/class/leds` 查看；把对应节点路径发出来
  可以再加进自动列表。

## 已知限制

- 只实现 fbdev 后端，未实现 DRM/KMS。
- 镜像方向不能自动判断，需要命令行参数；校准只确定可触摸矩形，不负责
  反推 flip 轴或 X/Y 交换。
- 终端正文仍未按 UTF-8 宽字符排版，终端标题、提示和按键标签也没有翻译；
  备用屏幕（`?1049h`，所以 `vim`/`top` 这类全屏程序显示会乱）、复制粘贴
  和鼠标也未支持。
- 只跟随主触摸点；不支持双指缩放/多点手势。
- 主页只提供终端、设置、校准三个入口；没有多窗口、应用切换、
  壁纸或动画。终端标签最多 5 个。
- 状态栏不显示 Wi-Fi 信号、SSID、温度、CPU 占用等信息；只显示时间、
  IPv4 和电池。
- 没有硬件按键、USB 键盘鼠标或屏幕旋转支持。
- 同时运行 Android SystemUI 会争抢 framebuffer。

## 可以考虑的扩展

后续可以考虑：

1. **DRM/KMS 后端**：主线手机/开发板只有 `/dev/dri/card0` 时直接开 dumb
   buffer + legacy modeset，让“从主线到下游”无死角。
2. **一次点击的触摸校准**：在启动时显示一个左上角目标，用第一次点击
   反推 flip-x/flip-y（交换由长宽比决定），自动保存到配置。
3. **应用启动区**：扫描一个目录中的可执行脚本并显示成方块，提供比
   term/setting/calib 更多的入口。
4. **硬件按键**：音量键调亮度/翻历史；USB 键盘/鼠标支持。
5. **状态栏增强**：Wi-Fi 信号/SSID、充电功率、温度、CPU 占用；电池历史
   曲线。
6. **横屏 UI 和 90° 旋转**：设备天然横屏或需要旋转安装时，界面和触摸
   映射一起旋转。
7. **终端增强**：备用屏幕、UTF-8 宽字符排版、复制粘贴、`PgUp/PgDn` 键、
   屏幕尺寸变化时重排。
8. **启动方式**：提供 `init.rc` 服务示例、开机自动启动脚本和日志重定向。

## 源码结构

```text
src/main.c       参数解析、主循环（poll 触摸 + pty + 状态刷新）
src/fbdev.c      framebuffer 探测、mmap、像素格式、后台缓冲刷新、FBIOBLANK/MTK 电源 ioctl
src/calib.c      整屏“十”字触摸校准界面
src/config.c     配置文件读写（touch_area / brightness / off_timeout / lock_screen / double_tap_wake / bar_height / status_margin_left / status_margin_right / theme_accent / wifi_backend / language）
src/gfx.c        矩形/圆角、UTF-8 文字、8x16/16x16 位图绘制（支持 clip）
src/font8x16.h   8x16 VGA 位图字体（来源见文件头）
src/lang.c       语言状态、翻译回退和字形访问
src/lang-zh_cn.c 中文翻译表（`lang-zh-cn` 编译开关控制）
src/font_zh_cn.c GB2312 16x16 点阵字库（GNU Unifont 子集，生成文件）
src/input.c      evdev 触摸屏扫描、protocol A/B 解析、坐标自动映射
src/vt.c         终端屏幕、回滚历史、VT100/xterm 解析与渲染
src/pty.c        pty + shell 子进程、窗口大小、信号清理
src/ui.c         主页/设置/锁屏/状态栏/电源菜单与触摸分发
src/home.c       主页 app 注册表和自适应网格布局
src/terminal.c   终端标签、pty、VT 渲染、滚动和终端触摸
src/keyboard.c   独立屏幕键盘模块（终端和 WiFi 密码输入共用）
src/wifi.c       WiFi 后端探测、状态、扫描、连接、隐藏网络与密码/SSID 解析
src/theme.c      主题调色板（`fb_theme`）和强调色预设
src/ui_kit.c     公共控件（标题栏、卡片、按钮、开关、滑块）
src/sysinfo.c    亮度、电池、IPv4 自动发现
tools/sim.c      x86 模拟器：脚本驱动真实 UI，输出 PPM
tools/ppm2png.py 无 Pillow 的 PPM→PNG 转换
tests/test_input.c 触摸映射和 protocol A/B 单元测试
tests/test_vt.c  终端解析、回滚和 resize 单元测试
tests/test_calib.c 校准配置与画“十”检测单元测试
scripts/build-musl.sh  使用 Debian arm64 musl 包构建二进制
scripts/menuconfig.py  交互式构建配置（`make menuconfig`）
scripts/gen_build_config.py  由 `.config` 生成 `src/build_config.h`
scripts/gen_font_zh_cn.py    从 GNU Unifont 生成 GB2312 字库表（开发工具，构建不需要）
```

## 许可

项目代码按 GPL-2.0 发布，见 `LICENSE`。内嵌的 8x16 字体来自 Linux 内核的
`lib/fonts/font_8x16.c`（VGA BIOS/cpi2fnt 字体，DejaVu 修改为公有领域），
详见 `docs/LICENSE.font`。中文语言包使用的 GB2312 点阵字库取自 GNU Unifont，
按 SIL OFL 1.1 / GPL-2+（含字体嵌入例外）发布，许可全文见
`docs/licenses/UNIFONT-LICENSE.txt`。预编译的 musl 版本静态链接了 MIT 许可的
musl libc。
