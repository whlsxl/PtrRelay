# PtrRelay

通过桌面键盘和鼠标操作相邻的手机或平板。macOS 使用 SwiftUI，Windows 使用 Win32 和 C++/WinRT，Linux 使用 GTK 4。共享 C++17 核心处理 Synergy 协议、输入与设备状态。开发预览版，未完成全平台实机验收。

## 当前能力

- 最多四台设备。三端内置服务均支持拖动、错位、同侧排列、设备串接和长边校准。支持独立逻辑尺寸与速度、暂停和断线重试。内置服务模式下 Ctrl + Alt + Home 返回本机。
- Android 可使用 USB AOA，或通过已授权的 ADB 启动 UHID 服务。后者支持主动发送中文，粘贴会覆盖手机剪贴板。macOS、Windows 提供蓝牙外设模式。
- [自由排列演示](docs/layout.html) 下载后用浏览器打开。桌面互控、自动剪贴板、独立 Android 伴侣端及文件传输见[扩展提案](docs/INTEROP.md)。

## 屏幕排列

三端按主屏的逻辑尺寸显示画布。Linux 在 X11 下优先读取主显示器，缺少主屏标识时采用 GDK 列表的第一块屏幕。将已连接的设备拖到主屏或另一台设备的边缘，松手吸附并保存。也可以在设备列表中选中设备，使用方向按钮或菜单放到主屏对应边缘中央。串接时，中间设备离线会暂停依赖它的边缘切换，重连后按原位置恢复。碰撞、仅接触角点或不足 1% 精度的接缝可能无法设置。重新排列将短暂重启本地输入服务，Ctrl + Alt + 1–4 按设备编号切换。显示条件变化导致冲突时，边缘切换暂停，请还原排列。外部服务自行管理屏幕位置。

校准时量取主屏和设备可视区的长边，不含边框，分别输入 20–5000 毫米。主屏长度全局共享。设备填 0 恢复逻辑尺寸，两项都填 0 停用全局校准。校准只调整画布比例和接缝。

三端均支持在 Android UHID 连接时读取像素尺寸和系统密度，首次读取成功后每 1.5 秒检查一次变化，旋转后自动更新。逻辑尺寸为像素乘 160 再除以 densityDpi。以 1080 × 2400、400 dpi 为例，逻辑尺寸为 432 × 960。手动修改尺寸后固定该值。未读到元数据时可手动指定尺寸。相对 HID 输入无法保证真实指针的像素落点。

## 构建与运行

干净检出可直接编译与测试。源码仓库不附带预编译运行组件。需要本地 Synergy 服务时，在构建前执行以下命令。仅使用外部服务时可省略 server，仅使用 AOA 或蓝牙时可省略 android。

```sh
python3 tools/runtime.py server android
```

[运行组件脚本](tools/runtime.py) 的 server 选项下载固定公开版本并验证 SHA-256。android 选项从[本地 Java 源码](native/android/PtrRelay.java)编译，不下载预编译 JAR。请使用 JDK 17 或 21，设置 ANDROID_HOME 指向已安装 Android SDK Platform 与 Build Tools 的目录，也可用 ANDROID_JAR 和 R8_JAR 指定 android.jar 与 D8/R8 工具。可先阅读[来源说明](NOTICE.md)。也可以将自己构建的兼容组件存入 runtime/。macOS 和 Linux 的服务文件名为 synergy-server，需有执行权限。Windows 使用 synergy-server.exe 及其运行库。UHID 需要 PtrRelay.jar 和可用的 adb。新增或替换组件后请用新的构建目录重新编译。

本地服务监听回环地址，默认端口 25800，UHID 默认端口 9945。外部模式使用明文 IPv4，默认端口 24800，仅在可信隔离网络中使用。请勿开放到公网。连接前检查目标设备和权限，分享日志前移除设备名称、标识和地址。

### macOS 12+

安装 Xcode 命令行工具。启动 build/native/PtrRelay.app，按需授予辅助功能与蓝牙权限。本地构建采用临时签名。

```sh
brew install libusb libuv pkg-config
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
