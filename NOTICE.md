# 许可与组件来源

本项目采用 [GNU GPL v3](LICENSE)。原生客户端源于 [UniControlHub](https://github.com/rohitsangwan01/uni_control_hub) 的原生化开发，沿用其 HID 报告描述符及设备协议，感谢原作者 rohitsangwan01 与贡献者。主要变化包括三套原生界面、C++ 连接核心、屏幕几何模型和回环测试。

- 编译依赖由系统或包管理器提供，包括 [libuv](https://github.com/libuv/libuv)、[libusb](https://github.com/libusb/libusb) 和 Linux 的 [GTK](https://www.gtk.org/)。
- 可选 Synergy 服务及 Windows 附属运行库来自[上游公开版本](https://github.com/rohitsangwan01/uni_control_hub/tree/1a77f8115e8734a4036d9fa1da96f7bbe25eed4e)。Android UHID 0.2 服务来自[公开的兼容服务源码和构建说明](https://github.com/whlsxl/uni_control_hub/tree/835469f873376e2f59c4a2d712931ea221c7bc29/uni_hub_android_server)。
- 上述可选组件不随仓库分发。校验和仅验证下载文件与固定版本一致。运行前请审查来源及兼容性，发布二进制包前分别核对各依赖的许可、源码提供及重新链接要求。
