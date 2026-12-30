# PtrRelay

通过桌面键盘和鼠标操作相邻的手机或平板。macOS 使用 SwiftUI，Windows 使用 Win32 和 C++/WinRT，Linux 使用 GTK 4。共享 C++17 核心处理 Synergy 协议、输入与设备状态。开发预览版，未完成全平台实机验收。

## 当前能力

- 最多四台设备。三端内置服务均支持拖动、错位、同侧排列、设备串接和长边校准。支持独立逻辑尺寸与速度、暂停和断线重试。内置服务模式下 Ctrl + Alt + Home 返回本机。
- Android 可使用 USB AOA，或通过已授权的 ADB 启动 UHID 服务。后者支持主动发送中文，粘贴会覆盖手机剪贴板。macOS、Windows 提供蓝牙外设模式。
- [自由排列演示](docs/layout.html) 下载后用浏览器打开。桌面互控、跨桌面剪贴板、Android 反向控制及文件传输见[扩展提案](docs/INTEROP.md)。

## 首次接入 Pad（预览）

在同一个局域网内，Mac 连接设置点「同步 Pad 信息」，Pad 点「发现局域网主机」。默认使用 Mac 系统电脑名称发布。可在连接设置改「局域网主机名」，清空后恢复系统名称。名称在发布期间对局域网可见，改名不会修改系统设置。选择 Mac 显示的主机名，核对两端验证码，一致才在 Pad 发送。Mac 可能需要本地网络权限。若能发现主机却连不上，在 Pad 的应用信息中检查 PtrRelay 的网络访问开关。部分系统即使已授予局域网权限仍可能单独禁止应用联网。Mac 在本机记住最近同步的分辨率和密度，可在布局页清除预览。同步不授权控制，跳过或失败仍可直接配对。仅蓝牙模式只等待蓝牙键鼠，不搜索调试设备。

- 使用调试连接时，在 Pad 授权 USB 或无线调试，在 Mac 选自动。优先 USB，其次已连接的无线 ADB。若使用独立 ADB 服务，在连接设置填写本机 ADB 服务端口并保存。留空使用系统默认值或已有环境配置。蓝牙备用另需配对并验证设备身份。
- 不使用调试时，选择仅蓝牙并保存，再按下文通过 Pad 验证。两端都更新后，签名包含屏幕尺寸和 DPI。旧版 Mac 不能验证新版 Pad 消息。
- 停止服务后勾选「边缘粘滞」并保存。开启时向外推至有效接缝并停留半秒即可跨屏，默认关闭。紧急退出和设备快捷键即时生效。首次跨屏可点「限时测试 20 秒」，进入远端后最多 4 秒，返回本机即停止服务。正常「启动服务」不受此限。

## 屏幕排列

三端按主屏的逻辑尺寸显示画布。Linux 在 X11 下优先读取主显示器，缺少主屏标识时采用 GDK 列表的第一块屏幕。将已连接的设备拖到主屏或另一台设备的边缘，松手吸附并保存。也可以在设备列表中选中设备，使用方向按钮或菜单放到主屏对应边缘中央。串接时，中间设备离线会暂停依赖它的边缘切换，重连后按原位置恢复。碰撞、仅接触角点或不足 1% 精度的接缝可能无法设置。Mac 拖动期间保持画布稳定，松手后直接按新布局计算跨屏落点。Windows、Linux 仍会短暂重启本地服务。Ctrl + Alt + 1–4 按设备编号切换。Android 优先显示系统设备名称，无法获取时回退到型号或连接标识。显示条件变化导致冲突时，边缘切换暂停，请还原排列。外部服务自行管理屏幕位置。

校准时量取主屏和设备可视区的长边，不含边框，分别输入 20–5000 毫米。主屏长度全局共享。设备填 0 恢复逻辑尺寸，两项都填 0 停用全局校准。校准只调整画布比例和接缝。

三端均支持在 Android UHID 连接时读取像素尺寸和系统密度，首次读取成功后约每 1.4 秒检查一次变化，旋转后自动更新。逻辑尺寸为像素乘 160 再除以 densityDpi。以 1080 × 2400、400 dpi 为例，逻辑尺寸为 432 × 960。手动修改尺寸后固定该值。未读到元数据时可手动指定尺寸。相对 HID 输入无法保证真实指针的像素落点。

## Mac 本机输入与紧急停止

连接设置中的外部地址留空，PtrRelay 通过 macOS 原生事件接口接管输入。启动时先移动到主屏内部，再从已连接的边缘移出。控制远端时菜单栏会显示停止快捷键。实体显示器优先。按住鼠标拖动时不切屏。

- 按 **Control + Option + Esc** 或在远端快速连按两次 **Esc**，立即停止接管。停止后需手动启动服务。
- 按 **Control + Option + Home** 只返回本机并解除锁定。没有 Home 键时可用紧急停止。
- 主循环失去响应、输入监听异常、远端控制期间设备掉线或 30 秒无输入会触发保护。休眠、切换用户或主屏配置变化也会停止接管。
- 新版 Android 桥接与 Mac 原生模式协商短心跳，主机停止响应时平板自行注销虚拟键鼠。外部服务器模式不安装 Mac 事件监听，按外部服务器的规则返回。

## Mac 自动连接 Android

在连接设置选择「自动 · UHID」并保存。USB 调试和无线调试分别需要预先授权。Mac 按 Android 硬件序列号归并 USB、无线服务名和 IP 地址，优先选择 USB。每秒左右重新检查已连接的 ADB 端点。无线端点必须已经出现在当前 ADB 服务的设备列表。不能读取硬件身份时，不按名称猜测设备。要固定到一台平板可配置环境变量 PTRRELAY_DEVICE，PTRRELAY_SERIAL 则固定单个传输端点，会限制自动切换。

开启蓝牙并从已配对列表选择对应平板即可准备备用通道。蓝牙与 ADB 地址匹配且已验证加密后复用同一个布局位置。USB 和无线 UHID 都不能工作时，已验证的蓝牙可接收键鼠。若 Mac 无法独立确认加密，仍须保留至少一路 ADB 用于核验。蓝牙不支持 UHID 的位置校正及剪贴板。传输切换先释放按键，重新移过边缘才会接管。剪贴板需要重新开启。

「连接设置」会显示 Mac 的设备控制授权状态。必要时点击「请求控制权限」，或点「在访达中显示」定位当前应用。重新签名后可能需要重新授权。用 --stopped 启动可忽略自动开启服务的偏好。

## Mac 经典蓝牙键鼠（实验性）

1. 打开「连接设置」并启用「蓝牙键鼠」，允许系统蓝牙权限。配对阶段可保持键鼠服务停止。
2. 点击「配对新设备」，在手机或平板的系统蓝牙设置中选择这台 Mac 的系统名称，核对两端配对码。配对入口会尝试向系统申请 90 秒的键鼠设备类别。系统可能不允许改变类别。已经配对的设备可以从「连接已配对设备」选择。
3. 对端主动连接时先核对名称，点击「允许此设备」。只在已配对且连接加密后转发。iPhone 指针需开启辅助触控。
4. 想仅通过蓝牙控制时，选择「仅蓝牙」并保存设置，再启动服务。此模式跳过 ADB 和 USB 扫描。若和 ADB 同时使用，请勿给同一设备启用两条输入路径。按 Control + Option + Esc 可紧急停止。
5. 蓝牙 HID 发送键盘、相对鼠标、滚轮和媒体键。使用新版 Pad 签名验证可同步屏幕尺寸。蓝牙不传剪贴板，无法读取全局指针位置，入屏只能近似对齐。可以在详情手动设置逻辑尺寸和速度。系统蓝牙配对与 HID 通道连接是两个步骤，对端需要支持经典蓝牙 HID 主机。断开服务不会删除系统配对。

### Android 17 应用验证，无需开发者模式

1. 安装按下文构建的 PtrRelay-Pad.apk，允许「附近设备」。先通过系统数字确认配对。Mac 停止服务后选择「仅蓝牙」，保存设置并打开「蓝牙键鼠」。
2. 在 Pad 点「连接已配对 Mac」并选择本机。下次可点「重连上次 Mac」。此时平板开始等待，重复点击不会重置倒计时或断开已有连接。请在倒计时结束前从 Mac「连接已配对设备」选择「用 Pad 验证」对应的平板。此操作可能短暂断开该平板的其他蓝牙服务，以刷新系统缓存的端口。
3. 在 Pad 前台看到指纹后，与 Mac 上的 12 位十六进制指纹逐位核对。相同才点「与 Pad 一致，允许此设备」。不一致则停止验证。Mac 启动服务后移过边缘。验证期间 Pad 可切换应用，锁屏、撤权、停止验证或验证超时会中止连接。需要重新选择并确认。
4. Caps Lock 每次变化只转发一次按下和释放。有锁定指示灯回报时，Mac 连接设置会显示状态。大小写异常时，在控制平板期间松开其他按键，按一次 Control + Option + K 切换远端大写锁定。该操作会释放按住的键，不会在每次连接时强制改变大小写。Control + Option + Esc 紧急停止仍优先。

仅支持能报告经典蓝牙安全连接、数字确认配对和 AES-128 的 Android 17 设备。服务在 Pad 端监听，Mac 只主动连接选定的已配对平板。Android 应用使用系统密钥库签名新鲜挑战，Mac 核对签名与短期有效性。手动对照指纹绑定当前会话，不代表系统级硬件证明。自动模式的备用选择规则未改变。

Android 可选「蓝牙 + ADB 验证」。当 macOS 无法报告已加密时，先保存此模式，再从 Mac 选择已配对的平板。只连接一台已授权的 Android 设备，或设置 PTRRELAY_SERIAL。使用本地 SDK 的 adb 或通过 PTRRELAY_ADB 指定绝对路径。ADB 仅读取本机蓝牙地址及连接状态，约每 3 秒复核，键鼠仍通过蓝牙发送。部分系统会隐藏地址或不提供连接详情，无法验证时自动断开。仅蓝牙模式不调用 ADB。

如果平板显示已连接但键鼠通道未建立，可从已配对列表选择「重连」。这会暂时断开 Mac 与该平板之间的其他蓝牙服务，不会删除配对。

## Mac 与 Android 平板

使用新版 Android 桥接程序，以 UHID 模式连接已授权设备。在 Mac 的设备详情中按需开启以下选项。两个开关默认关闭，暂停设备或断开 ADB 会话后需要重新开启。

- **英文直输** 将短时间内连续输入的可打印 ASCII 字符合并为文本，经平板粘贴，避免中文输入法自动组词。常规模式保留平板输入法。中文可在 Mac 详情中完成选词再点击发送。直输和发送都会覆盖平板剪贴板，请勿用于密码。
- **双向同步纯文本剪贴板** 在 Mac 设备列表或详情启用，每次仅选一台平板。开启后复制新文本，另一端更新剪贴板，不自动粘贴。Mac 原生模式连接 Android 13 及以上时，开启同步可用 ⌘A / Ctrl+A 全选、⌘C / Ctrl+C 复制。应用需支持系统编辑动作。同步关闭时使用原始硬件键盘事件。单条最多 65536 个 UTF-8 字节。跳过已识别的敏感标记，无法识别未标记的机密文本。Android 反向同步依赖系统允许 ADB shell 读取剪贴板。
- **鼠标位置** 进入平板时根据实际像素和逻辑尺寸计算目标，支持系统反馈时尝试校准。仅收到成功反馈后显示“入屏已校准”。移动时结合设备速度设置、逻辑尺寸与实测指针位移调整下一次移动量。仍使用相对 HID，设备加速可能引入偏差。

桥接程序通过心跳检测断线，在原 ADB 目标仍可用时自动重试。无线调试关闭、配对失效或目标地址变化时可能需要手动重连。Mac 可用 `--start` 请求启动服务，须先授予辅助功能权限。本地临时签名更新后若不能启动，请在系统设置的辅助功能中重新添加新版本。

Android 前台工具显示设备名、分辨率、密度和键盘、鼠标各自的注册状态，提供开发者选项、硬件键盘设置和手动刷新。注册状态不能证明桌面端当前已取得控制权。Android 10 及以上可在应用前台且虚拟鼠标已连接时请求低延迟 Wi-Fi，离开前台或断开鼠标时释放。此选项默认启用，使用 WAKE_LOCK 权限，可能增加耗电，实际效果由设备和网络决定。工具还支持接收系统分享、编辑和复制纯文本，不申请互联网访问权限。运行 `bash tools/companion.sh` 生成 `build/PtrRelay-Pad.apk`。默认使用 Android SDK 平台 android-37.2 和 Build Tools 37.0.0，可用 ANDROID_PLATFORM 和 BUILD_TOOLS 指定本地版本。调试签名只用于本机开发，保留 build 目录中的密钥以便覆盖升级。应用本身不提供后台读取权限。

如使用专用 ADB，可在启动桌面进程前设置 PTRRELAY_ADB 指向 adb 文件，PTRRELAY_SERIAL 限定唯一目标，并通过 ADB 自身的 ANDROID_ADB_SERVER_PORT 选择服务端口。

## 构建与运行

干净检出可直接编译与测试。源码仓库不附带预编译运行组件。Windows、Linux 需要本地 Synergy 服务时，在构建前执行以下命令。仅使用外部服务时可省略 server，仅使用 AOA 或蓝牙时可省略 android。

```sh
python3 tools/runtime.py server android
```

[运行组件脚本](tools/runtime.py) 的 server 选项下载固定公开版本并验证 SHA-256。android 选项从[本地 Java 源码](native/android/PtrRelay.java)编译，不下载预编译 JAR。请使用 JDK 17 或 21，设置 ANDROID_HOME 指向已安装 Android SDK Platform 与 Build Tools 的目录，也可用 ANDROID_JAR 和 R8_JAR 指定 android.jar 与 D8/R8 工具。可先阅读[来源说明](NOTICE.md)。也可以将自己构建的兼容组件存入 runtime/。Linux 的服务文件名为 synergy-server，需有执行权限。Windows 使用 synergy-server.exe 及其运行库。UHID 需要 PtrRelay.jar 和可用的 adb。新增或替换组件后请用新的构建目录重新编译。

Windows 和 Linux 的本地服务监听回环地址，默认端口 25800，UHID 默认端口 9945。外部模式使用明文 IPv4，默认端口 24800，仅在可信隔离网络中使用。请勿开放到公网。连接前检查目标设备和权限，分享日志前移除设备名称、标识和地址。

### macOS 12+

安装 Xcode 命令行工具。Mac 本机模式不启动 Synergy，不监听 25800 端口。启动 build/native/PtrRelay.app，按需授予辅助功能与蓝牙权限。本地构建采用临时签名。

```sh
brew install libusb libuv pkg-config
python3 tools/runtime.py android  # 使用 Android UHID 时执行
bash native/macos/build.sh
sh native/tests/test.sh
```

### Windows x64

使用 Visual Studio 2022 C++、Windows SDK、CMake 和 vcpkg。PowerShell 中执行以下命令，然后从 build/win/Release 启动 PtrRelay.exe。

```powershell
vcpkg install libuv:x64-windows libusb:x64-windows
cmake -S native -B build/win -A x64 "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_INSTALLATION_ROOT/scripts/buildsystems/vcpkg.cmake"
cmake --build build/win --config Release
ctest --test-dir build/win -C Release --output-on-failure
```

### Linux x64

以 Ubuntu 24.04 为例。启动 build/linux/PtrRelay。优先使用 X11，Wayland 全局输入待验证。

```sh
sudo apt-get install build-essential cmake pkg-config libgtk-4-dev libuv1-dev libusb-1.0-0-dev python3
cmake -S native -B build/linux -DCMAKE_BUILD_TYPE=Release
cmake --build build/linux --parallel
ctest --test-dir build/linux --output-on-failure
sh native/tests/test.sh
```

## 协作

[需求矩阵](dev-docs/requirements/index.md) · [计划和验证](dev-docs/plans/index.md) · [协作规则](AGENTS.md) · [GPL v3](LICENSE)

运行 python3 tools/check_docs.py 检查文档链接与需求编号。回环测试使用模拟设备与临时目录，不向真实手机发送输入。
