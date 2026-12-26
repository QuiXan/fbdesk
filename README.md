# fbdesk

> 本项目由 **DeepSeek（AI 编程助手）** 创建，代码、测试、文档和截图均由 AI 生成。
> GitHub 仓库：<https://github.com/QuiXan/fbdesk>

一个直接写 Linux framebuffer 的极简“桌面”，面向手机、开发板和仅剩
fbdev/evdev 的环境。它不依赖 X11、Wayland、DRM、libinput、字体或图标
资源，所有界面、终端模拟器、屏幕键盘和触摸处理都在一个静态二进制里。

目标场景是 Android 厂商内核（已针对 Kirin 710 的 `huawei,ts_kit` 和
小米 hermes 的 `mtk-tpd` 行为实现）以及仍提供 `/dev/fb0` 的主线内核。

## 构建

需要 `aarch64-linux-gnu-gcc`。默认构建 glibc 静态版：

```sh
make                 # ./fbdesk，约 905 KiB
make musl            # ./fbdesk，约 194 KiB（更小，推荐）
make sim             # x86 模拟器 ./sim（需要 host cc）
make test            # 触摸映射/protocol A/B + 终端解析器单元测试
./fbdesk --scan-input   # 在目标机上列出所有 input event 节点（诊断）
```

仓库里预编译的 `fbdesk` 是 `make musl` 生成的版本。`make musl` 会把
Debian 的 arm64 `musl`/`musl-dev` 两个 `.deb` 下载到 `.musl-cache` 并解压到
`.musl-sysroot`，不需要 root，也不会安装到系统。默认镜像源是
`mirrors.sustech.edu.cn`，可用环境变量覆盖：

```sh
DEBIAN_MIRROR=https://deb.debian.org/debian MUSL_VERSION=1.2.6-2 make musl
```

## 效果图

![lock](docs/screenshots/lock.png)
![home](docs/screenshots/home.png)
![home pressed](docs/screenshots/home-pressed.png)
![term](docs/screenshots/term.png)
![term symbols](docs/screenshots/term-symbols.png)
![setting](docs/screenshots/settings.png)
![calibrated home](docs/screenshots/home-calibrated.png)
![calibration](docs/screenshots/calibration-done.png)
![power menu](docs/screenshots/power-menu.png)
![power menu on lock screen](docs/screenshots/power-menu-lock.png)
![term scrollbar](docs/screenshots/term-scroll.png)

（截图由 x86 模拟器生成，状态栏中的电池是模拟值。）

## 特性

- 直接映射 `/dev/fb0` 或 `/dev/graphics/fb0`，支持 16/24/32bpp 和任意
  RGB 位域（BGRA8888、RGBA8888、RGB565、BGR24 等），不依赖 `fb_write`，
  用一块后台缓冲绘制后一次性拷贝到 framebuffer，避免闪烁和撕裂。
- 自动扫描 `/dev/input/event*` 找触摸屏：
  - 支持 evdev MT protocol B（`ABS_MT_SLOT`）和 protocol A
    （`SYN_MT_REPORT`，Kirin 的 `huawei,ts_kit` 就是这种），也支持只有
    `ABS_X/ABS_Y + BTN_TOUCH` 的单点触摸。
  - 根据 `INPUT_PROP_DIRECT`、设备名关键字、`BTN_TOUCH`、MT 能力打分，
    跳过鼠标、触摸板和传感器。可用 `--touch` 强制指定节点。
  - 自动做 X/Y 交换：比较触摸 ABS 范围的长宽比和屏幕长宽比，谁更接近就
    用哪种映射。`--swap` / `--no-swap` 可覆盖。
  - 镜像（flip）无法从范围猜出，用 `--flip-x` / `--flip-y` 校正。
- 启动锁屏：启动时显示大号 **秒级** 时间（现在只在屏幕中间保留时间，
  日期和 `Locked` 已去掉）和底部 `Slide right to unlock` 滑条。
  **按住滑块头**向右拖，滑块 1:1 跟随手指，拖到接近右端（进度 ≥ 85%）
  松手解锁；拖不够会回弹。其他位置的滑动不响应。`--no-lock` 可跳过启动
  锁屏。
- 空闲策略：设置页可选熄屏时间（默认 **1 分钟**），挡位 `30s`、`1m`、
  `3m`、`5m`、`10m`、`30m`、`永不`。到达设定时间就熄屏；熄屏前 **10 秒**
  会先回到锁屏并把亮度降到最大亮度的约 **10%**（例如 1 分钟挡位在第 50
  秒执行）。`永不` 关闭自动锁屏/变暗/熄屏。熄屏后需要 **500ms 内双击**亮屏
  （第一次轻点只预备，拖动不算；亮屏回到锁屏并恢复亮度，不会误触解锁）。
  触发预熄屏后任意触摸会先恢复亮度并继续正常的锁屏操作。
  空闲计时由触摸 DOWN/MOVE/UP 重置，终端输出不会重置。
- 背光保护：熄屏会把背光写成 0、预熄屏会写约 10%。正常退出会恢复之前
  亮度；下次启动若发现背光为 0 会自动设为 60%（`--brightness` 可覆盖），
  避免“程序在跑但屏幕全黑”。
- 顶部状态栏：桌面/终端/设置页显示时间（带秒）、IP 和电池；**锁屏时**
  只保留电池，时间和 IP 隐藏。状态栏高度按屏幕高度的 **6%** 计算；
  `term`/`setting` 的应用标题栏保持 7%。电池从
  `/sys/class/power_supply/*` 读取（优先 `battery/capacity`，否则用
  `charge_now/full` 或 `energy_now/full`）；没有电池时显示 `AC`。
- 电源菜单：点击状态栏右侧的电池图标（或百分比）弹出四项：
  `lock`（锁屏）、`screen off`（熄屏）、`reboot`（重启）、`power off`
  （关机）。重启和关机需要再点一次 `confirm`，并且菜单/确认框**没有自动
  超时**（期间不触发预熄屏、自动锁屏或熄屏）；点面板外或 `cancel` 关闭。
  按钮使用更大的字号和高度。已经在锁屏页时，`lock` 按钮变灰且不可点；
  关闭“锁屏页”总开关后 `lock` 也变灰。固件不支持直接重启时会尝试
  `/system/bin/reboot`、`/sbin/reboot` 等。
- 设置页新增 **`lock screen` 开关**：关闭后启动直接进主页，空闲超时不再
  进入锁屏页（仍会变暗/熄屏），熄屏后双击唤醒回到之前的页面；电源菜单的
  `lock` 也被禁用。该开关会保存到配置的 `lock_screen` 字段。
- 熄屏省电检查（0.16）：熄屏后停止 framebuffer 绘制、光标闪烁、网络/电池
  刷新和 pty 读取，主循环 poll 从 200ms 调到 1s；但程序仍然持有
  `fbdesk` wake_lock，因此系统不会真正进入深度 suspend。
- 主页三个圆角方块图标：绿色 `term`、蓝色 `setting`、橙色 `calib`。
  按下/按住时用白色外描边高亮，松手确定；滑到另一个图标再松手会改选
  （0.18）。只重绘受影响图标区域，主页渐变也只重画 clip 内的行，不增加
  常驻定时器或全屏刷新。
- 字体与缩放：状态栏字号为 `u`（1080 宽下 3 倍，约 48px 高），与应用
  标题栏、键盘键帽、设置页标签和 `system` 诊断信息一致；终端正文仍保持
  `u-1`，保留更多显示行数。设置页过长的诊断行按空格自动换行。
- 键盘布局（0.14）：
  - 顶部一行：`esc`、`tab`、`home`、`end`、四个方向键；
  - 第一页：`shift` 行末尾是 `del`（代替原来的逗号），底行为
    `ctrl`、`?123`、`alt`、空格、`.`、`/`、`enter`；原来的 `-` 槽位
    换成 `.`，原来的 `.` 槽位换成 `/`；逗号移到第二页的符号行；
  - 第二页：原来数字键换成 `f1`~`f12`；`tab` 从底行移到顶部；`del`
    移到倒二行最右端，和第一页的 `del` 位置保持一致，原来底行的空间
    加宽吸收；符号行的 `?` 仍保留；
  - `alt` 是粘滞键，和 Shift/Ctrl 一样按一次作用于下一个键；会先发送
    ESC 前缀。`f1`~`f12` 发送标准 xterm 序列（F1-F4 为 ESC O P/Q/R/S）。
- 滑块（0.14）：锁屏和设置亮度共用一个外观：圆角长条 + 与条同高的
  圆角方形滑块头；锁屏滑块头在左边，设置亮度滑块头随亮度移动。亮度
  两个按钮为正方形，边长等于滑块厚度（`24*u`），每按一次亮度原始值
  变化 1。锁屏仍需要从滑块头起拖，≥85% 解锁。
- 按钮松手触发（0.17）：键盘、主页图标、标题栏 `< back`/`hide|kb`、
  亮度 `-`/`+`、`lock screen` 开关、电池图标和电源菜单按钮都在**手指
  松开**时才生效；按下只高亮。键盘可以在按住时滑到另一个键再松手，
  以松手位置为准；主页图标、亮度 `-`/`+`、电源菜单选项也支持滑动改选。
  滑杆和锁屏滑块仍然是按下即开始拖动、松手结算。
- 亮度显示：不再显示百分比，设置页显示原始值 `当前/最大值`（例如
  `150/255`，最大值从 `max_brightness` 动态读取，最小有效值 1）；
  滑块和按钮都按原始值 1 步进。`--brightness N` 命令行参数仍按 1..100
  的百分比解释。
- 设置页的“screen off”是 7 挡分段滑块：`30s`、`1m`、`3m`、`5m`、
  `10m`、`30m`、`never`；可以点挡位或左右拖动，挡位吸附。
- 配置保存：当前保存以下字段到第一个可用配置文件
  （`FBDESK_CONFIG`、`$HOME/.config/fbdesk.conf`、
  `/root/.config/fbdesk.conf`、`/data/local/tmp/fbdesk.conf`、
  `/tmp/fbdesk.conf`）：
  - `touch_area`：校准出的可触摸矩形；
  - `brightness`：原始背光值（不是百分比）；
  - `off_timeout`：熄屏时间秒数（0 表示永不）；
  - `lock_screen`：是否启用锁屏页（1 启用，0 关闭）。
  设置里改亮度或熄屏时间、完成校准都会保留其它字段；启动时自动加载，
  但 `--brightness` 命令行选项优先于配置里的亮度。
  旧版本的 `$HOME/.fbdesk.conf` / `/root/.fbdesk.conf` 会在首次加载时自动
  迁移到 `~/.config/fbdesk.conf`，成功后删除旧文件。
- UI 缩放基准 `u` 从截断改为四舍五入（并保证主页三个图标不超宽）：校准后
  的可用区域往往只比整屏窄几个像素（例如 local-9 实测 1063x1803），旧算法
  会从 3 倍直接掉到 2 倍，导致“校准后字突然变小”；现在 1063 宽仍按 3 倍
  渲染。重新执行自身时也改用真实文件名，进程名恢复为 `fbdesk`，`killall
  fbdesk` 能杀干净。
- 触摸区域校准：点主页的 `calib`，程序会以**整块物理屏幕**（包括之前
  不可点的下沿）进入校准界面，提示画一个大的“十”：
  - 先从左边缘横拖到右边缘，松手；
  - 再从最上方竖拖到能摸到的最下方（进入死区后线会自动停），松手。
  - 两条笔画分别达到屏宽 70% / 屏高 35% 后，取所有触摸点的包围盒作为新的
    可触摸矩形；显示 `Calibrated: WxH at (x,y)` 约 0.9 秒后保存并重新加载
    桌面（直接进主页，不再过锁屏）。不可触摸区域会被涂黑且不再显示内容。
  - 校准结果存到 `$FBDESK_CONFIG`，否则 `$HOME/.config/fbdesk.conf`、
    `/root/.config/fbdesk.conf`、`/data/local/tmp/fbdesk.conf` 中第一个可写
    路径。桌面启动时自动加载。
  - 也可以命令行直接 `fbdesk --calibrate`；`fbdesk --reset-touch-area` 会删除
    保存的校准并恢复整屏。触摸事件仍按物理屏幕映射，再减去校准区域偏移；
    区域外按下会被忽略，拖动到区域外会夹到边缘。
- 正常退出（信号、`timeout`、`kill` 等）时，在关闭 framebuffer 前把整屏
  写成不透明纯黑并执行一次 pan，因此面板不会停在最后一帧桌面/锁屏画面。
  `SIGKILL` 无法捕获，这种情况不会清屏。
- 局部刷新：UI 维护一个 dirty rectangle，带裁剪地只重绘该区域，并只把这
  一块从后台缓冲拷到 `/dev/fb0`。锁屏拖动时只重画滑条（1080x2310 上约
  912x166，占全屏约 6%），终端输出只重画文本区，状态栏变化只刷状态栏；
  主循环按约 60fps 上限（最小间隔 16ms）合并连续事件。MTK 上每次 present
  仍会 pan 一次（这是驱动要求），但绘制和拷贝的像素量大幅减少。
- 终端：
  - 打开时自动弹出屏幕键盘，可点右上角 `hide`/`kb` 收起或展开。
  - 真实 pty + shell（`/bin/sh`，没有则 `/system/bin/sh`；可用环境变量
    `FBDESK_SHELL` 覆盖），支持管道、重定向、Ctrl-C 等正常终端操作。
  - 键盘顶部固定一行：`esc`、`home`、`end`、`left`、`up`、`down`、
    `right`；下面默认是标准 QWERTY 布局（数字行、qwerty、asdf+del、
    shift+zxcvbnm、底行）。
  - 底行第二个键（PC 键盘 Win 键的位置）是第二页开关：主页显示
    `?123`，第二页显示 `abc`，同一个键来回切换。第二页有数字、常用
    符号（``- _ = + / \ | ~ ` "``、`! @ # $ % ^ & * ( )`）、括号
    （`[ ] { } < > ; : ' ?`）以及 `tab`、`del`、空格和 `enter`。
  - 每一页只有一个 `enter`（修复了之前字母页和底行两个 Enter 的问题）。
  - Shift 和 Ctrl 是一次性粘滞键。
  - 终端光标以约 500ms 间隔闪烁；有键盘输入或终端输出时立即恢复显示并
    重新计时。
  - 在终端文字区域**向下拖动**（手指往下）查看更早的 256 行回滚历史，
    向上拖回到底部。右侧滚动条**只在离开底部（查看历史）时才出现**，
    加粗到 `8*u`，可以直接按住滚动条快速拖动；回到最底部后自动隐藏。
  - 内置精简 VT100/xterm 解析：光标移动、擦除、滚动区域、换行、插入/
    删除、SGR 16 色、256 色和 24 位色（映射到 16 色）等。
  - shell 退出后显示提示，按 Enter 重新启动。
- 设置：
  - 亮度 `-` / `+`（每次 5%）和可拖动滑条，最小保留 1%，避免纯触摸下
    把屏幕调到全黑无法恢复。
  - 显示当前 framebuffer、触摸节点和映射、电池、背光路径、网络接口等
    诊断信息。
- 默认写 `/sys/power/wake_lock` 防止 Android 在桌面上时自动灭屏，
  `--no-wake-lock` 可关闭。
- 静态链接、无运行时依赖。使用 musl 的 arm64 版本约 194 KiB；glibc
  静态版本约 905 KiB。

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
请在 Android 显示/输入服务已停止的容器里运行，或把它作为唯一的 UI。
`--grab` 会独占触摸节点（`EVIOCGRAB`），适合 Android 仍在运行输入服务
但桌面要接管触摸的情况；如果 Android 已经不再读触摸，不加也可以。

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
```

`Ctrl-C`、`SIGTERM` 或 `kill` 退出；退出时会恢复触摸 grab、释放
wake_lock、关闭 shell。时间来自 libc 的 `localtime`：在没有
`/etc/localtime` 的 Android 根命名空间里，用 `TZ=Asia/Shanghai` 之类
指定时区，否则会显示 UTC。

## 已做的验证

- `make test` 全部通过：触摸自动换轴、坐标映射、protocol A/B 解析、
  VT 解析/回滚/resize、校准配置读写、画“十”的笔画/包围盒判定、短笔画
  拒绝、丢失 UP 时新 DOWN 仍能收尾旧笔画。
- x86 模拟器里用真实的 pty 和 `/bin/sh` 验证了屏幕键盘输入、Shift、
  Ctrl-C、符号页、回滚滑动、收起/展开键盘、退出后 Enter 重启 shell、
  亮度按钮/滑条和设置页。
- 预编译的 arm64 musl 二进制在 `qemu-aarch64` 下对着真实的 Linux
  framebuffer（vmwgfx 的 `/dev/fb0`，1280x800，32bpp）运行并成功显示
  主页；实测读回的 framebuffer 画面：
  ![real fb](docs/screenshots/real-fb-1280x800.png)
- 启动锁屏在模拟器里验证：从滑块拖到一半松手会回弹；从滑块拖到右端解锁；
  在滑块以外区域滑动不响应。状态栏改为 7% 屏幕高度后，1080x2310 截图中
  从 192px 降到 161px。对 vmwgfx 的 `/dev/fb0` 运行后发 SIGTERM，程序退出
  后重新读 framebuffer，RGB 全为 0，确认“退出清屏”生效。
- 0.5 把锁屏滑块改为“只从滑块起拖、1:1 跟随手指”，并在主循环里把重绘
  合并到约 30fps，解决 0.4 滑块灵敏度过高和卡顿的问题。
- 0.6 在模拟器里验证了局部刷新：拖滑块只画滑条区域，设置页拖动亮度只画
  亮度面板，终端 `seq 1 80` 只画终端文本区，历史滚动只画标题+文本区；
  各页面截图与全量重绘结果一致，没有残留/花屏；`make test` 全部通过。
  0.6 还把帧间隔上限从 30ms 调到 16ms，在局部刷新变轻后允许滑条更跟手。
- 0.7 在模拟器里验证：键盘顶部 `esc/home/end/←/↑/↓/→` 与标准布局、每页
  单个 Enter、`?123`↔`abc` 同键来回切换、第二页符号输入（会在 shift、
  符号页、符号页内部的字符间自动切页），`echo 'A_b/C-1.2,3#4?5'` 输出
  正确；终端光标按 1→0→1 闪烁；`idle 41` 从 TERM 回到 LOCK，`idle 61`
  关背光（亮度 70→0），触摸唤醒后回到 LOCK 且亮度恢复为 70。
- 0.8：`make test` 额外通过校准测试；模拟器用 `--area 0,0,1080,1500`
  验证桌面只画在 1080x1500 的矩形里、下面 420px 保持纯黑，主页三个图标
  和更窄的标题栏布局正常；校准界面渲染冒烟也检查了初始提示和完成提示。
- 0.9：把熄屏唤醒从“任意触摸”改为“双击亮屏”。模拟器验证 `idle 61` 后
  单次 `tap` 仍然 `screen_off=1`、亮度 0；连续两次 `tap` 后回到锁屏、
  `screen_off=0`、亮度恢复 70。`make test` 全部通过。
- 在 local-9 上用临时 uinput 虚拟触摸屏注入十字，跑通了真实设备上的
  `--calibrate → 保存配置 → exec 重载桌面` 链路：保存下 `1080x1531`，
  重载后 framebuffer 最下面一个非黑像素在 y=1530，确认死区不显示；测试
  完成后已删除临时配置，实际可触摸区域仍需用真实手指在校准界面里画一次。
- 0.10：修复“0.9 启动后屏幕全黑”。原因是上一次运行时 60 秒空闲把背光
  写到 0，进程退出/被杀后没有恢复，之后 fbdesk 启动时也不点亮背光。现在
  启动时若发现背光为 0 会恢复到 60%，正常退出若处于熄屏会恢复之前的亮度，
  `--calibrate` 模式也先确保背光打开；在 local-9 上从背光 0 启动 0.10 后
  背光恢复、画面可见。
- 0.11：放大字体后在模拟器里检查了 1080x1920、1080x2310 和 720x1280：
  设置页长行自动换行、不会超出屏幕；720 宽下状态栏 IP 会自动缩一号，
  不再和时间重叠；键盘和标题栏文字变大后仍能放进按键/标题栏。
- 0.12：用 local-9 校准出来的真实区域 `5,4,1063,1803` 在模拟器里验证：
  `u` 仍为 3（不会掉到 2），主页三图标、状态栏、键盘和设置页都按 3 倍
  布局；设置页诊断行在 1063 宽下自动换行。`make test` 全部通过。
- 0.13：在 1063x1803 校准区域里用模拟器验证了新键盘：第一页 `tab` 在
  `esc` 与 `home` 之间、`del` 在 `shift` 行、底行为 `alt`；第二页整行
  `f1`~`f12` 且 `tab` 已移走；用 `od -c` 确认 F1 发送 `^[OP`、Alt+a
  发送 `^[a`；用 `echo 'A_b/C-1.2,3#4?5'` 确认逗号和 `/` 仍可输入。
  锁屏和设置的新扁平滑块、6% 高的状态栏也分别在 1080x1920 和
  1080x2310 下检查了布局。
- 0.14：在 1051x1793 校准区域里验证：第一页底行为 `.` `/`，第二页 `del`
  在倒二行最右端且和第一页对齐；亮度显示 `71/100`、`-`/`+` 每次只改 1；
  设置滑块和锁屏滑块共用同一扁平外观；`screen off` 七挡点击/拖动可切换；
  默认 1 分钟时 `idle 51` 回到锁屏并把亮度降到 10/100，`idle 61` 熄屏，
  单次轻点不亮、双击恢复 70/100；`never` 挡位下 `idle 100` 不锁屏不熄屏；
  设置改动写入配置（测试用 `FBDESK_CONFIG` 临时文件确认 `brightness` 和
  `off_timeout` 落盘、并且不覆盖 `touch_area`）。
- 0.15：配置文件默认路径改为 `~/.config/fbdesk.conf`，旧的
  `~/.fbdesk.conf` 首次加载时自动迁移。模拟器验证状态栏在桌面/终端/设置页
  显示时间和 IP、锁屏只显示电池；终端向下拖动查历史、滚动条随 `hist_view`
  移动；电池菜单四项可弹出，reboot/power off 需二次确认，确认框停留
  `idle 100` 仍不自动锁屏/熄屏。*重启/关机的真实执行需在设备上手动确认，
  模拟器只验证 UI 和 `power_action` 标志。*
- 0.16：模拟器验证电源菜单按钮放大、锁屏时 `lock` 变灰且点击无效；
  `lock screen` 开关关闭后 `idle 21` 只变暗不锁屏、`idle 31` 熄屏且
  双击唤醒回到原页面；`lock_screen=0` 与 touch_area/brightness/off_timeout
  一起写入配置。`make test` 覆盖了新配置字段的共存与 area 重置保留逻辑。
- 0.17：模拟器验证：终端底部时滚动条隐藏，滑出历史后出现；拖动加粗的
  滚动条能把 `hist_view` 从 12 快速改到 54。键盘按住 `a` 滑到 `b` 再松手
  实际输入 `b`；电源菜单在锁屏页 `lock` 灰色不可点，点击候选项和确认按钮
  均在松手时生效，确认框 `idle 100` 仍不自动关闭；`lock screen` 开关写入
  `lock_screen=0`。
- 0.18：UI 统一化。主页三个图标改为圆角方形，按下出现白色描边；按钮、
  菜单选中态和键盘高亮统一使用蓝色填充，方角半径统一到同一套尺度
  （小控件 `2u`、按钮/面板 `8u`、大图标 `16u`）。按下态只重绘变化的图标
  区域（`mark_home_icon`），主页渐变只画 clip 行；没有引入额外定时器。
  模拟器确认按下的图标出现描边、滑到另一个图标会改选、松手后按新图标
  执行。
- 在 local-9（Redmi Note 2，Linux 3.10.108-LOS-16.0+，`mtkfb`
  1080x1920，32bpp）上实际运行：`/dev/input/event2` 的 `mtk-tpd` 被识别，
  `raw x[0..1080] y[0..1920] -> 1080x1920 swap=0 flipx=0 flipy=0 (MT-B)`，
  电池、背光 `/sys/class/leds/lcd-backlight/brightness` 和 IPv4 也都读到。
- local-9 真机实际手指点击已验证：点 `setting` 进入设置、点 `< back` 回主页、
  点 `term` 进入终端、终端区域滑动、再次返回主页都正常；触摸方向不需要
  flip/swap。
- local-9 上确认了两个厂商内核细节，并已在 0.3 修正：
  1. 3.10 的 `EVIOCGNAME`/`EVIOCGBIT` 成功时返回拷贝字节数（正数），不能
     用 `!= 0` 判错；
  2. MediaTek `mtkfb` 会忽略启动后的第一次 `FBIOPAN_DISPLAY`，并且要靠
     pan 才触发显示管线。只 pan 一次会出现“/dev/fb0 里已经是新画面，但
     面板还停在主页”的现象，看起来就像点击无效。0.3 对 `id` 含 `mtk` 的
     framebuffer 在每次 present 后都 pan；其他驱动可用
     `FBDESK_PAN_EACH=1` 强制同样行为。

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
| Kirin 710 / nova 5i（`huawei,ts_kit`） | `huawei,ts_kit` | protocol A，无 slot，`input_mt_sync` | `/sys/class/leds/lcd_backlight0/brightness` | `/dev/fb0`（hisifb0，BGRA8888） |
| 小米 hermes（`mtk-tpd`） | `mtk-tpd` | 取决于触摸 IC：有 `ABS_MT_SLOT` 走 B，否则 A | `/sys/class/leds/lcd-backlight/brightness` 或 `/sys/class/backlight/*` | `/dev/fb0`（MTK_FB，1080x1920） |
| 主线内核 | evdev 触摸屏 | A 或 B | `/sys/class/backlight/*` 或 `leds/*backlight*` | 需要 `/dev/fb0`（simpledrm、DRM fbdev 模拟或原生 fbdev） |

> 主线内核注意：**当前版本只有 fbdev 后端**。如果主线内核只提供
> `/dev/dri/card0` 且没有 `CONFIG_DRM_FBDEV_EMULATION`，则还需要一个
> DRM/KMS 后端，见下面的扩展建议。

## 设备节点与常见问题

- 没有 `/dev/fb0`：试 `--fb /dev/graphics/fb0`；Android 上可能是容器里没有
  绑定 `/dev/fb0`。`ls -l /sys/class/graphics/` 可看实际 fb 名称。
- `FBIOGET_VSCREENINFO` 失败或 `bpp` 不在 16/24/32：看内核
  `CONFIG_FB` / 驱动配置。
- 找不到触摸：先运行 `fbdesk --scan-input`。它会列出每个
  `/dev/input/event*` 的打开结果、`name`、`EV/ABS/PROP`、`BTN_TOUCH`、
  `keyword`、`classify`（CANDIDATE 还是 rejected）以及 ABS 范围。例如
  local-9（3.10 内核，Redmi Note 2）上的触摸节点是：
  `/dev/input/event2`、`name=mtk-tpd`、`PROP=POINTER|DIRECT`、
  `MT_X min=0 max=1080`、`MT_Y min=0 max=1920`，分类为 `CANDIDATE score=105`。
  如果是权限不足，`open failed` 会直接显示原因；也可以看
  `dmesg | grep -i -E 'input|touch|tpd'`，再 `--touch /dev/input/eventN`。
- 旧内核（3.10 等）的 `EVIOCGNAME` / `EVIOCGBIT` 成功时返回的是拷贝的
  字节数而不是 0；fbdesk 0.2 起按“只有负返回值才是错误”处理。0.1 在这类
  内核上会把所有 event 节点误判成 ioctl error，导致触摸找不到。
- 点击有触摸日志但画面不切换（MTK）：`mtkfb` 会忽略启动后的第一次
  `FBIOPAN_DISPLAY`，0.3 已对 MTK framebuffer 每帧 pan。其他厂商驱动如果
  也只在 pan 时刷新，可用 `FBDESK_PAN_EACH=1 fbdesk` 强制每帧 pan。
- 触摸方向反了：先试 `--flip-x`、`--flip-y`；如果 X/Y 方向整体转了 90°
  但自动判断没换，用 `--swap`。设置页的 `mapping` 行会显示当前采用的
  交换/镜像和原始范围。
- 终端打不开：确认 `/dev/ptmx` 和 `/dev/pts` 已挂载。Android 原生系统
  默认有；chroot 需要 `mount -t devpts devpts /dev/pts`。
- 屏幕仍会自动熄灭：确认以 root 运行、`/sys/power/wake_lock` 可写；有些
  Android 内核还需要停掉 system_server 的 PowerManager 或改
  `settings put system screen_off_timeout 2147483647`。
- 亮度 `n/a`：没有找到可写的 backlight/leds 节点。用
  `ls /sys/class/backlight /sys/class/leds` 查看；把对应节点路径发出来
  可以再加进自动列表。

## 已知限制

- 只实现了 fbdev 后端，未实现 DRM/KMS。
- 镜像方向不能自动判断，需要命令行参数；现有校准只确定可触摸矩形，
  还没有用于反推 flip 轴/X-Y 交换的校准界面。
- 终端不支持 UTF-8/CJK 字形（非 ASCII 显示成 `?`）、宽字符、备用屏幕
  （`?1049h`，所以 `vim`/`top` 这类全屏程序显示会乱）、复制粘贴和鼠标。
- 只跟随主触摸点；不支持双指缩放/多点手势。
- 锁屏会在启动和预熄屏时出现；熄屏时间可在设置里选择固定挡位，还没有
  手动立即锁定（电源键/菜单）和电源菜单、多窗口、应用切换；没有图标/
  壁纸/动画。
- 状态栏不显示 IP；设置页的 `network` 行显示的是 libc 能看到的 IPv4，
  不读取 Android 的 `WifiManager`，也不显示 Wi-Fi 信号、SSID。
- 同时运行 Android SystemUI 会争抢 framebuffer。

## 可以考虑的扩展

已经做进去的“小扩展”：屏幕键盘收起、终端回滚与滑动、Ctrl/Shift/符号
页/方向键、系统诊断页、自动换轴、启动亮度、防休眠。

下面这些没有做，等确认要不要加：

1. **DRM/KMS 后端**：主线手机/开发板只有 `/dev/dri/card0` 时直接开
   dumb buffer + legacy modeset。这样“从主线到下游”才真正无死角。
2. **一次点击的触摸校准**：在启动时显示一个左上角目标，用第一次点击
   反推 flip-x/flip-y（交换仍由长宽比决定），把结果写入
   `/data/local/tmp/fbdesk.conf`，下次自动加载。
3. **电源菜单**：点状态栏电池弹出 `reboot` / `poweroff` / `exit` /
   `cancel`，长按空白处熄屏。
4. **配置文件**：`fbdesk.conf` 保存基础选项和亮度，启动时不再背长参数。
5. **应用启动区**：除了 term/setting 再放一个 `files`/`scripts` 页面，扫描
   `/data/local/tmp/fbdesk.d/*.sh` 或指定目录的可执行文件并显示成方块。
6. **硬件按键**：音量键调亮度/翻历史，电源键锁屏；USB 键盘/鼠标支持。
7. **状态栏增强**：Wi-Fi 信号/SSID、充电功率、温度、CPU 占用；电池历史
   曲线。
8. **横屏 UI 和 90° 旋转**：设备天然横屏或需要旋转安装时，界面一起转，
   触摸映射也一起转。
9. **终端增强**：备用屏幕、UTF-8 子集（只嵌入用到的汉字位图）、复制
   粘贴、`PgUp/PgDn` 键、屏幕尺寸变化时重排。
10. **更多设置**：自动亮度、屏幕旋转、手动立即锁定/电源菜单、可自定义的
    熄屏挡位，以及配置编辑器。
11. **启动方式**：提供 `init.rc` 服务示例、开机自动启动脚本和日志重定向。

## 源码结构

```text
src/main.c       参数解析、主循环（poll 触摸 + pty + 状态刷新）
src/fbdev.c      framebuffer 探测、mmap、像素格式、后台缓冲刷新、可用区域
src/calib.c      整屏“十”字触摸校准界面
src/config.c     配置文件读写（touch_area / brightness / off_timeout / lock_screen）
src/gfx.c        矩形/圆角/8x16 位图文字绘制（支持 clip 和原点偏移）
src/font8x16.h   8x16 VGA 位图字体（来源见文件头）
src/input.c      evdev 触摸屏扫描、protocol A/B 解析、坐标自动映射
src/vt.c         终端屏幕、回滚历史、VT100/xterm 解析与渲染
src/pty.c        pty + shell 子进程、窗口大小、信号清理
src/ui.c         主页/设置/终端界面、屏幕键盘、状态栏、触摸逻辑
src/sysinfo.c    亮度、电池、IPv4 自动发现
tools/sim.c      x86 模拟器：脚本驱动真实 UI，输出 PPM
tools/ppm2png.py 无 Pillow 的 PPM→PNG 转换
tests/test_input.c 触摸映射和 protocol A/B 单元测试
tests/test_vt.c  终端解析、回滚和 resize 单元测试
tests/test_calib.c 校准配置与画“十”检测单元测试
scripts/build-musl.sh  使用 Debian arm64 musl 包构建更小静态二进制
```

## 许可

项目代码按 GPL-2.0 发布，见 `LICENSE`。内嵌的 8x16 字体来自 Linux 内核的
`lib/fonts/font_8x16.c`（VGA BIOS/cpi2fnt 字体，DejaVu 修改为公有领域），
详见 `docs/LICENSE.font`。预编译的 musl 版本静态链接了 MIT 许可的 musl
libc。
