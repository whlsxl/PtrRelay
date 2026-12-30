# Android 无开发者模式接入与局域网时延研究

基线 d73923f。以下是设计建议和隔离实验。调研时尚未实现。后续蓝牙验证已改由 Pad 监听、Mac 主动连接，实测见[开发记录](../../dev-docs/plans/desktop.md)。局域网控制服务仍属提案。

## F04、F14 蓝牙验证

Mac 继续作为经典蓝牙 HID 键鼠，Android 系统充当 HID 主机。应用可以引导系统配对，在用户允许后连接 Mac 的独立安全 RFCOMM 服务。不要在 Pad 上注册 [BluetoothHidDevice](https://developer.android.com/reference/android/bluetooth/BluetoothHidDevice)，该接口把 Pad 变成外设，注册还会禁用系统 HID 主机。应用不承诺静默配对或强制连接系统 HID 配置文件。

| Android 能力 | 处理方式 |
|---|---|
| API 37 | 申请 BLUETOOTH_CONNECT，读取同一已配对 Mac 的 getBondStatus 和 getEncryptionStatus。指定 TRANSPORT_BREDR，核对配对算法、配对方式、加密算法和密钥长度 |
| 36.1 | 支持当前加密状态查询。缺少同等配对证据时保留现有验证路径 |
| API 36 | 可收到 ACTION_ENCRYPTION_CHANGE，可能错过已经建立的连接。不能凭旧广播放行 |
| 更早系统 | 继续使用 Mac 可验证的纯蓝牙或显式授权的 ADB 辅助模式 |

接口依据见 [BluetoothDevice](https://developer.android.com/reference/android/bluetooth/BluetoothDevice)、[BondStatus](https://developer.android.com/reference/android/bluetooth/BondStatus) 与 [EncryptionStatus](https://developer.android.com/reference/android/bluetooth/EncryptionStatus)。已核对本地 SDK。尚未实测这对设备是否返回完整配对资料。

1. Mac 和 Pad 首次互相核对身份。应用在已认证的 [RFCOMM 套接字](https://developer.android.com/reference/android/bluetooth/BluetoothDevice#createRfcommSocketToServiceRecord(java.util.UUID)) 上与 Mac 双向认证。设备凭据使用平台密钥库，首次绑定需双方确认。蓝牙地址和设备名都不能单独作为认证凭据。
2. Mac 核对 RFCOMM 对端与两条 HID 通道的设备一致。Android 必须核对同一台 Mac 的经典蓝牙链路，保持现有安全等级，拒绝不明算法、缺失身份、非安全配对和不足 16 字节的密钥。BLE 连接、配对记录、应用的布尔值都不足以证明当前 HID 链路安全。
3. 每次连接重新发起会话挑战。仅在当前已认证会话和短期有效的验证结果下允许输入。切换设备、失去权限、锁屏、连接变化、验证超时或用户撤销时立即停止发送并归还 Mac。验证不可用时提示用户，禁止静默开启 ADB。验证通道全程可只用蓝牙。
4. 先在无全局监听的测试程序中验证首次配对、已配对重连、后台限制、撤权和旧会话失效。首次验证只显示成功或失败，绝不记录设备地址或真实按键。独立应用仍需用户授权，无法承诺免安装。

## F14、F15 局域网传输

- 推荐首版把系统键鼠交给蓝牙，局域网用于状态、经授权的剪贴板和 Pad 反控 Mac。普通应用不能依靠套接字获得跨应用输入权限，参见 [Android 权限声明](https://android.googlesource.com/platform/frameworks/base/+/refs/heads/main/core/res/AndroidManifest.xml)。[无障碍手势](https://developer.android.com/reference/android/accessibilityservice/AccessibilityService#dispatchGesture(android.accessibilityservice.GestureDescription,android.accessibilityservice.AccessibilityService.GestureResultCallback,android.os.Handler)) 是触屏操作。[输入法](https://developer.android.com/reference/android/inputmethodservice/InputMethodService#getCurrentInputConnection()) 只能向当前编辑连接输入。两者都需要明确授权，不能完整替代物理鼠标与键盘。
- 后续对需要全局 UHID 的开发者模式，另测只通过 ADB 启动桥接、业务数据走独立双向认证 TLS 的方式。只允许桥接主动连接已绑定主机，现有回环协议不得暴露在局域网。普通 APK 不获得桥接权限。
- 使用 [Android 局域网权限](https://developer.android.com/privacy-and-security/local-network-permission) 处理目标 API 37 的发现与直连。连接采用标准 TLS 1.3 双向认证，首次扫码核验，允许撤销。鼠标移动使用带序号的最新绝对位置和有限队列，跨越点击、滚轮、按键和屏幕旋转时设置顺序边界。按键和释放保持可靠有序，文件及剪贴板不占用输入队列。另行比较 QUIC 数据报承载移动，不能丢失松键。低延迟 [Wi-Fi 锁](https://developer.android.com/reference/android/net/wifi/WifiManager#WIFI_MODE_FULL_LOW_LATENCY) 受前台与亮屏条件限制。

## 隔离回显测试

Mac 和 Android 17 Pad 使用同一无线网络。通过 ADB 启动短暂 Java 回显程序，分别连接无线 ADB reverse 和局域网 TLS 1.3。直连固定临时证书、限制来源并核验一次性令牌。每包 16 字节随机数据，关闭 Nagle，连接预热后在 Mac 单调时钟下测往返，不读取真实输入。每组以 8 毫秒目标周期发 350 包，校验每个回包，顺序为 ADB、TLS、TLS、ADB，再反转顺序。各组结果按执行顺序列出。

| 路径 | 各组中位数（毫秒） | 各组 P95（毫秒） | 超过 50 毫秒 |
|---|---|---|---|
| 无线 ADB | 111.22、73.37、49.08、60.64 | 239.67、175.45、144.32、154.28 | 982 / 1400 |
| 局域网 TLS | 44.74、34.74、29.58、28.11 | 113.33、115.31、113.06、103.56 | 388 / 1400 |

另测等回包后再延时 55 毫秒发送，每组 40 包。两组 ADB 中位数为 37.43 和 30.93 毫秒，两组 TLS 为 33.23 和 34.31 毫秒，低频下未见稳定优势。初版多线程测试有一组校验未完成，整轮剔除，以上连续数据来自重跑的单事件循环测试。

直连在本次连续负载下降低了积压，未消除尖峰。结果包括收发调度和回程，不是指针显示延迟。测试未走普通 APK 的权限、前后台和节电路径，未验证首次安装免 ADB。下一步在普通应用中复测授权、实际发包间隔、接收侧队列、失焦和重连，再决定是否引入其他传输协议。
