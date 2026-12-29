# UniControlHub Native

通过桌面键盘和鼠标操作相邻的手机或平板。macOS 使用 SwiftUI，Windows 使用 Win32 和 C++/WinRT，Linux 使用 GTK 4。共享 C++17 核心处理 Synergy 协议、输入与设备状态。开发预览版，未完成全平台实机验收。

## 当前能力

- 每个方向最多一台设备。拖动交换、独立虚拟尺寸与速度、暂停和断线重试。内置服务模式下 Ctrl + Alt + Home 返回本机。
- Android 可使用 USB AOA，或通过已授权的 ADB 启动 UHID 服务。后者支持主动发送中文，粘贴会覆盖手机剪贴板。macOS、Windows 提供蓝牙外设模式。
- [自由排列演示](docs/layout.html) 下载后用浏览器打开。按 DPI 对齐、任意排列尚未接入正式客户端。桌面互控、自动剪贴板、独立 Android 伴侣端及文件传输见[扩展提案](docs/INTEROP.md)。

## 构建与运行

干净检出可直接编译与测试。源码仓库不附带预编译运行组件。需要本地 Synergy 服务时，在构建前执行以下命令。仅使用外部服务时可省略 server，仅使用 AOA 或蓝牙时可省略 android。

```sh
python3 tools/runtime.py server android
```

[下载脚本](tools/runtime.py) 使用固定公开版本并验证 SHA-256。可先阅读[来源说明](NOTICE.md)。也可以将自己构建的兼容组件存入 runtime/。macOS 和 Linux 的服务文件名为 synergy-server，需有执行权限。Windows 使用 synergy-server.exe 及其运行库。UHID 需要 UniHubServer_0.2.jar 和可用的 adb。新增或替换组件后请用新的构建目录重新编译。

本地服务监听回环地址，默认端口 25800，UHID 默认端口 9945。外部模式使用明文 IPv4，默认端口 24800，仅在可信隔离网络中使用。请勿开放到公网。连接前检查目标设备和权限，分享日志前移除设备名称、标识和地址。

### macOS 12+

安装 Xcode 命令行工具。启动 build/native/UniControlHub.app，按需授予辅助功能与蓝牙权限。本地构建采用临时签名。

```sh
brew install libusb libuv pkg-config
bash native/macos/build.sh
sh native/tests/test.sh
```

### Windows x64

使用 Visual Studio 2022 C++、Windows SDK、CMake 和 vcpkg。PowerShell 中执行以下命令，然后从 build/win/Release 启动 UniControlHub.exe。

```powershell
vcpkg install libuv:x64-windows libusb:x64-windows
cmake -S native -B build/win -A x64 "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_INSTALLATION_ROOT/scripts/buildsystems/vcpkg.cmake"
cmake --build build/win --config Release
ctest --test-dir build/win -C Release --output-on-failure
```

### Linux x64

以 Ubuntu 24.04 为例。启动 build/linux/UniControlHub。优先使用 X11，Wayland 全局输入待验证。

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
