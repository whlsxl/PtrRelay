# 四端互通与显示器排列提案

[交互原型](layout.html) 可在本地浏览器打开。macOS、Windows、Linux 已接入相邻屏幕吸附、同侧错位排列、串接和分段链接。三端均已接入 Android UHID 的逻辑尺寸上报。其余能力见[计划](../dev-docs/plans/interop.md)。

## F11 屏幕与坐标

- 每台设备可以有多块屏幕。记录设备和屏幕稳定标识、当前方向的像素尺寸、系统逻辑尺寸、可选实体宽高、位置和在线状态。主屏原点为左上角，向右和向下为正。其他屏幕可为负坐标。
- 默认按系统逻辑尺寸排列。优先读取系统报告的实际逻辑宽高。每轴换算系数为该轴像素数除以逻辑长度。仅在缺少逻辑尺寸时用缩放值估算。Android 的 densityDpi 表示界面密度，不能直接充当实测 PPI。
- 手动输入两块屏幕可视区的长边毫米数。设备布局长边等于主屏逻辑长边乘以两者实测长度之比，短边按设备宽高比换算。设备逻辑分辨率和指针速度保持独立。Android 首次上报成功后仅在尺寸或密度变化时再次上报。手动固定的尺寸保持不变。
- 参考 [macOS 显示器设置](https://support.apple.com/en-ie/guide/mac-help/mh40768/mac)，拖动后吸附到相邻屏幕，允许同侧多台、错位和串接。仅通过有长度的公共边穿越。点接触、空隙、重叠、离线、路由歧义均禁止自动跳转。接缝采用左闭右开区间。孤立设备支持显式快捷键切换。原型中断开的拖动会回退。
- 例子：3840 × 2160 主屏按 200% 缩放，右侧手机按 250% 缩放、顶部下移 120 个逻辑单位。主屏右边缘 y=640 px 对应手机左边缘 y=(640/2−120)×2.5=500 px。不同分辨率往返允许一个目标像素的取整误差。
- 接入时将现有按方向命名的 Synergy 会话改为独立设备标识。由布局计算每条接缝在源和目标边缘的范围，验证随附服务对分段链接的支持。外部服务仍服从服务器配置。现有相对 HID 无法保证手机真实指针落点，需实测绝对定位或取得端侧位置反馈；未提供反馈时明确标注近似模式。

## F12 控制权和 F13 剪贴板

| 平台 | 发出、接收键鼠 | 双向纯文本 |
|---|---|---|
| macOS | 检查[输入监控](https://support.apple.com/en-asia/guide/mac-help/mchl4cedafb6/27/mac/27)和辅助功能授权，拒绝时停用对应方向 | NSPasteboard |
| Windows | 普通桌面可用。受 [SendInput 完整性级别](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendinput)限制，不能承诺控制提权窗口或安全桌面 | 剪贴板更新通知与 Unicode 文本 |
| Linux | X11 优先，Wayland 按桌面环境支持情况请求 InputCapture 和 RemoteDesktop 会话 | X11 选择区或 [Clipboard Portal](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.Clipboard.html)，后者依赖兼容会话 |
| Android | 接收沿用 AOA 或授权 UHID。反控优先做前台触控板、键盘和[有焦点的鼠标捕获](https://developer.android.com/develop/ui/views/touch-and-input/gestures/movement) | [Android 10 起](https://developer.android.com/about/versions/10/privacy/changes)普通应用失去焦点后不能任意读取剪贴板。先做前台复制、分享至电脑和主动取回，默认输入法模式单独评估 |

现有原生客户端将 Synergy 剪贴板共享关闭，只提供主动发字和 Android UHID 粘贴。新增互通须在明确配对后独立授权键鼠、剪贴板读取与写入。沿用本机回环服务，禁止将现有明文监听直接暴露在局域网。设备间使用成熟的双向认证加密连接和可撤销配对。每次只有一个输入来源和一个目标，切换、休眠、锁屏或掉线时释放按键并归还本地控制权，保留 Ctrl + Alt + Home。

首版只同步 64 KiB 以内 UTF-8 纯文本。默认关闭自动同步。来源设备和事件 ID 去重，写入后抑制本地回送。对端更新与本机复制冲突时保留本机内容，允许手动取回。跳过已标记敏感的内容，不记录正文，不在重连时重放旧内容，不自动按下粘贴键。

## 交付顺序和验收

1. 接入三端布局编辑器、屏幕信息读取和持久化。验证同侧双屏、负坐标、旋转、拔掉中间设备、错误接缝和紧急返回。
2. 建立可信设备配对，以 macOS 和 Windows 两机为首个闭环，补齐桌面接收端、控制权交接和双向文本。再接 Linux X11、Wayland。逐方向验证复制一次只到达一次，断线无粘键，未配对设备不能收发。
3. Kotlin 与 Jetpack Compose 开发可选 Android 伴侣端。页面包括扫码确认、连接与权限、屏幕校准、触控板和键盘、文本收发。分别展示普通模式和已授权 UHID 模式。无 App 的 USB 路径继续可用。验证后台受限时有明确提示，前台反控退出后立即释放控制权。
