# UniControlHub 功能与竞品分析（历史基线）

这份研究记录了 PtrRelay 独立开发前的选型依据。下文的功能对照和优先级保留调研时的结论。PtrRelay 当前能力见[使用说明](../../README.md)，验收状态见[开发计划](../../dev-docs/plans/index.md)。

分析基于 [main 的 1a77f81](https://github.com/rohitsangwan01/uni_control_hub/tree/1a77f8115e8734a4036d9fa1da96f7bbe25eed4e)（2025-10-25），比 v0.0.8 多 8 个提交。依据为源码、项目说明、独立 Dart 函数测试和竞品官方资料。未启动完整应用或进行真机测试。下文的“缺失”指所分析的上游版本未发现对应用户流程，不推断外部 Synergy 服务或系统本身的能力。

**建议优先服务于电脑旁边放着手机或平板的用户。** 他们已经能把光标移到另一台设备上，下一步最需要的是准确粘贴一段中文、随时把光标收回来，以及下次使用时不用重新配置。

## 现有功能与边界

Flutter 桌面程序在 Windows、macOS、Linux 上运行。内置 Synergy 服务处理光标跨屏，Dart 客户端把事件转换成 HID 键鼠报告，再通过下列通道送到设备。用户直接看手机或平板的屏幕。也可填写外部 Synergy 或 Barrier 服务地址、端口和客户端名。[连接说明](https://github.com/rohitsangwan01/uni_control_hub/blob/1a77f8115e8734a4036d9fa1da96f7bbe25eed4e/lib/app/data/info_data.dart) · [客户端](https://github.com/rohitsangwan01/uni_control_hub/blob/1a77f8115e8734a4036d9fa1da96f7bbe25eed4e/lib/app/client/client.dart) · [输入处理](https://github.com/rohitsangwan01/uni_control_hub/blob/1a77f8115e8734a4036d9fa1da96f7bbe25eed4e/lib/app/client/client_screen.dart)

| 使用场景 | 已有能力 | 限制 |
|---|---|---|
| Android 手机或平板接 USB | AOA 模拟硬件键鼠，无需 ADB | 仅有线，Windows 下可能中断 ADB，可能需要安装驱动 |
| Android 有线或无线调试 | UHID 支持已接入 ADB 的设备，推送 JAR 并启动服务 | 需先配置 ADB，部分旧设备可能遇到权限问题 |
| iOS 蓝牙 | 从 Windows 或 Mac 模拟蓝牙外设 | 项目提示需开辅助触控显示指针，Linux 未启用此入口。未单独验证 iPadOS |
| 日常操作 | 四向跨屏、方向记忆、锁鼠热键、反向滚动、媒体键、启动应用时自动启动服务、USB 自动检测选项 | 自动检测受平台限制，自动启动服务不代表开机自启或自动恢复全部连接 |

依据见 [README](https://github.com/rohitsangwan01/uni_control_hub/blob/1a77f8115e8734a4036d9fa1da96f7bbe25eed4e/README.md)、[平台开关](https://github.com/rohitsangwan01/uni_control_hub/blob/1a77f8115e8734a4036d9fa1da96f7bbe25eed4e/lib/app/data/capabilities.dart)、[设置](https://github.com/rohitsangwan01/uni_control_hub/blob/1a77f8115e8734a4036d9fa1da96f7bbe25eed4e/lib/app/modules/setting/settings_view.dart) 和 [UHID 连接](https://github.com/rohitsangwan01/uni_control_hub/blob/1a77f8115e8734a4036d9fa1da96f7bbe25eed4e/lib/app/communication/uhid/uhid_communication.dart)。

## 对照 OneMouse

[比较页](https://onemouse.pages.dev/zh/compare) 由 OneMouse 团队编写，未直接评测 UniControlHub。下表结合其[功能说明](https://onemouse.pages.dev/zh/features)和[连接指南](https://onemouse.pages.dev/zh/guide)整理。不同系统和通道的功能有差异。

| 功能 | UniControlHub | OneMouse |
|---|---|---|
| 电脑控制 Android 实屏 | 已有，AOA 或 UHID | 支持，常规连接需 Android 无障碍权限 |
| 无账号局域网配对 | 部分。可用无线 ADB 或手填外部服务，缺少应用内扫码和短码配对 | 支持二维码或六位码 |
| 纯蓝牙 | iOS 已有，项目明确提示 Android 不稳定 | Windows 到 Android、Windows 与 Windows/Mac 之间为测试功能 |
| 桌面互控 | 有服务端和移动设备桥接，未发现直接把另一台电脑作为本机输入接收端的完整流程 | 支持 Windows 和符合要求的 Apple 芯片 Mac |
| 设备布局 | 已有上下左右选择和虚拟尺寸编辑，尺寸共用一个存储值 | 可拖动设备到屏幕边缘 |
| 文本剪贴板 | 部分。电脑向设备模拟输入，无法完整发送中文，未见反向同步 | 支持的连接可跨设备粘贴，受 Android 权限和应用限制 |
| 文件、截图 | 缺少用户文件收发、图片共享和跨屏拖放 | Android 可通过传输页或分享菜单发送。跨边缘拖文件限支持的 Windows/Mac 局域网组合 |
| 账号发现 | 缺少同账号设备列表 | 可选 Google 账号，连接受网络条件影响 |
| 手机通知和手势 | 未见通知转发、快捷回复或按应用配置的手势 | 可授权通知、选择应用，部分通知可回复，手势需开启 |
| 手机反控电脑、游戏手柄 | 未见 Windows 画面回传、触控反控或虚拟手柄 | 需兼容版本，蓝牙不传视频，手柄有 Windows 架构和驱动要求 |

### 两个直接影响体验的问题

1. **粘贴可能丢字。** [服务配置](https://github.com/rohitsangwan01/uni_control_hub/blob/1a77f8115e8734a4036d9fa1da96f7bbe25eed4e/lib/app/services/synergy_service.dart#L171) 关闭 Synergy 剪贴板共享。[粘贴处理](https://github.com/rohitsangwan01/uni_control_hub/blob/1a77f8115e8734a4036d9fa1da96f7bbe25eed4e/lib/app/client/client_screen.dart#L198) 将本地文本逐字符转成按键。[字符映射](https://github.com/rohitsangwan01/uni_control_hub/blob/1a77f8115e8734a4036d9fa1da96f7bbe25eed4e/lib/app/client/report_handler.dart#L130) 对未知字符返回 0。独立运行原函数，输入 `A中B文` 得到 `[4, 0, 5, 0]`，表情 🙂 得到两个 0。此测试仅验证映射，不代表手机实际显示结果。手机自身输入法仍可用于打字。仅打开 Synergy 开关无法补齐手机端读写剪贴板的能力。
2. **多设备布局容易互相影响。** [尺寸编辑](https://github.com/rohitsangwan01/uni_control_hub/blob/1a77f8115e8734a4036d9fa1da96f7bbe25eed4e/lib/app/modules/dashboard/widgets/client_mouse_widget.dart#L45) 写入[全局尺寸](https://github.com/rohitsangwan01/uni_control_hub/blob/1a77f8115e8734a4036d9fa1da96f7bbe25eed4e/lib/app/services/storage_service.dart#L57)，手机和平板无法分别保存宽高。[客户端](https://github.com/rohitsangwan01/uni_control_hub/blob/1a77f8115e8734a4036d9fa1da96f7bbe25eed4e/lib/app/client/client.dart) 在恢复方向缓存前创建屏幕对象，[退出逻辑](https://github.com/rohitsangwan01/uni_control_hub/blob/1a77f8115e8734a4036d9fa1da96f7bbe25eed4e/lib/app/client/client_screen.dart#L160) 则读取创建时的固定方向。建议实测更改方向和重启后光标从哪一侧退出，暂不判定为已复现故障。

## 其他同类应用值得借鉴的部分

| 参考产品 | 可借鉴的具体做法 |
|---|---|
| [scrcpy](https://github.com/Genymobile/scrcpy) | 同时提供 USB/TCP 投屏控制、双向复制粘贴和免调试 OTG。先借鉴 Android 文本通道，投屏可独立评估 |
| [Deskflow](https://github.com/deskflow/deskflow) | 桌面共享剪贴板和 Linux Wayland 支持。若扩展桌面互控，需单独验证 Wayland 的限制 |
| [PowerToys Mouse Without Borders](https://learn.microsoft.com/en-us/windows/powertoys/mouse-without-borders) | 指定设备热键、重连快捷键、剪贴板文件传输。适合改善多设备切换 |
| [Apple 通用控制](https://support.apple.com/en-us/102459) | 按真实位置排列 Mac 和 iPad，向支持的应用拖放内容 |
| [Synergy 4 Dragon 测试版](https://support.symless.com/hc/en-us/articles/51566926920209-What-is-Synergy-4-Dragon-how-is-it-licensed-and-how-do-I-get-the-beta) | 按比例呈现屏幕，保存家庭与办公布局，显示连接状态并传文件。这些功能不能推定为本项目随附服务已提供 |

## 建议开发顺序与验收标准

| 顺序 | 内容 | 如何验证 |
|---|---|---|
| P0 | 修复粘贴丢字，优先在 Android ADB 通道实现 Unicode 发送。纯 HID 遇到不可表示的文字时明确提示 | 测试中文、重复字母、换行、表情和混合文本。支持的通道逐字一致，其他通道不静默丢字 |
| P0 | 按设备保存方向和尺寸，增加强制返回本机、指定设备快捷键，区分 ADB 离线和未授权 | 同时接手机和平板，重启后各自恢复布局。拔线后可取回键鼠，单台未授权不阻塞其余设备 |
| P1 | 可选 Android 配套应用，支持免调试局域网配对、撤销信任、断线重连、双向文本和文件收发 | 关闭 USB 调试后完成首次配对。权限不足时提示限制，撤销后不能自动重连，文件可取消且不覆盖同名文件 |
| P2 | 依需求增加通知、桌面接收端、账号发现、远程画面或手柄 | 分别评估权限、平台维护和使用频率，保留无账号 USB 和蓝牙控制 |

如果主要目标是多台电脑互控，建议将桌面接收端提前到 P0，先评估与 Deskflow 等现有客户端的互操作性。若主要目标是电脑控制移动设备，保留现有轻量连接方式，把需要额外权限的数据功能做成可选项。
