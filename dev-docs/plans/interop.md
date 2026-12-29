# 跨设备里程碑

[验收条件](../requirements/interop.md) · [设计说明](../../docs/INTEROP.md)

| 编号 | 里程碑 | 状态与下一步 |
|---|---|---|
| F11 | P0 布局模型和 P1 接入 | PtrRelay 首版已接入 macOS 主屏逻辑尺寸、同侧错位、按设备保存和 Synergy 百分比分段。三端共享 Android UHID 连接时的密度换算。native/tests/tests.cpp 和 loopback.py 在 macOS arm64 验证边缘冲突、模拟上报、配置重载及离线撤回。基于 2994fb8 接入 Win32 和 GTK 4 画布，三端共用吸附、居中和重叠检测。在 macOS arm64 通过三种画布宽度、负偏移、拖动期间暂停、服务重载与新进程恢复测试。基于 fda2645 加入长边校准、串接和 Android 显示变化上报。macOS arm64 单元和回环测试通过，覆盖校准比例、模拟旋转、串接双向配置、中间设备离线与逆序重连。Android 桥接程序编译通过。native/tests/android_smoke.py 使用模拟 ADB 验证型号拦截、握手和清理流程。实机待无线调试重新配对，尚未验收多屏穿越、旋转、校准精度和桌面拖动 |
| F14 | P2 配对 | 未实施。先确认身份核对、密钥存储与撤权方案 |
| F12 | P2 桌面互控 | 未实施。依赖 F14，由两台桌面设备验证控制权交接，再扩展到 Linux 和 Android |
| F13 | P2 文本 | 未实施。依赖 F14。先验证双向、防回送和敏感内容处理 |
| F15 | P3 Android | 未实施。优先前台反控、显示参数上报和主动分享 |
| F16 | P4 文件 | 未实施。确认接收授权、存储配额与中断恢复 |
| F17 | P4 通知 | 未实施。确认脱敏策略和权限撤销 |
| F18 | P4 投屏 | 未实施。确认系统录屏授权和传输范围 |
| F19 | P4 配置 | 未实施。先确认布局数据格式与兼容策略 |


### F11 Android 实机检查

先编译桥接程序，核对已授权的设备和型号，关闭该设备上的现有 PtrRelay 会话。仅针对获准测试的设备运行以下命令。脚本临时上传桥接程序，读取显示信息和输入设备注册情况，仅发送空键鼠报告，结束时撤销本次端口映射并删除临时文件。断网可能导致清理失败。

```sh
python3 tools/android.py
python3 native/tests/android_smoke.py --adb "$ADB" --server-port "$PORT" --serial "$TARGET" --model "$MODEL"
```
