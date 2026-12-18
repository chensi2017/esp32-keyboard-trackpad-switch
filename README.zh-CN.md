# ESP32 键盘 + 触控板双 Mac 切换器

使用 MAUS 鼠标替换触控板：[键盘 + 鼠标配置](docs/keyboard-mouse.zh-CN.md)。

待实施：[手机网页管理方案](docs/web-management-plan.zh-CN.md)。

[English](README.md)

让 Lofree 蓝牙键盘和苹果妙控板同时连接一块 ESP32。短按一次开发板上的
**BOOT**，两种输入一起切到另一台 Mac；切换时键盘和妙控板仍保持连接 ESP32。

本项目修改自 [Magic Keyboard Bridge ESP32](https://github.com/shawnuan/magic-keyboard-bridge-esp32)，
基于提交 `50def3247d6863979f0559a404166005f79c83c2`。保留上游历史，
许可证为 Apache-2.0，详见 [NOTICE](NOTICE) 和 [LICENSE](LICENSE)。

## 已验证的硬件和功能

- 原版 ESP32：实测 ESP32-D0WD-V3 v3.1，4MB Flash。
- Lofree `DOT 2@Lofree`：BLE 键盘，普通八字节键盘输入报告。
- Apple Magic Trackpad 2：`004c:0265`，经典蓝牙，基础相对移动与实体点击。
- 两台 Mac：各有独立、持久保存的 ESP32 BLE 通道身份。
- 构建环境：**ESP-IDF v5.4.2**。

两台 Mac 的打字、移动、点击及 BOOT 往返切换均已现场验证。
电脑端采用断开旧电脑、重连目标电脑的切换方式，不会让两台 Mac 同时保持在线。
上游的键盘和妙控板则保持连接，不因切换目标电脑而重连。

## 编译和烧录

先激活 ESP-IDF v5.4.2 开发环境，然后在仓库根目录执行：

```sh
idf.py set-target esp32
idf.py build
idf.py -p /dev/cu.usbmodemXXXX flash
```

请替换实际串口；Linux 常见端口为 `/dev/ttyUSB0`。
仓库包含 `sdkconfig.defaults`，生成的 `sdkconfig` 和构建产物不会提交。
本版本不启动 Wi-Fi 或 HTTP 控制服务。
需要支持经典蓝牙的原版 ESP32，S3/C3 不能直接替代。

[firmware](firmware/) 提供已上板验证的合并固件及 SHA-256 校验值。
合并固件从 `0x0` 烧录，属于全新部署，需要重新配置和配对。
当前项目用 `idf.py flash` 更新应用等构建分区时会保留 NVS 配对数据。
预编译固件是现场验证时的快照；重新编译的版本元数据和校验值可能不同。

## 首次配置

1. 给 ESP32 接 USB 电源，打开并唤醒键盘和妙控板。配置期间断开它们与 Mac 的直接连接。
2. 打开 115200 波特率串口控制台，也可以使用仓库中的 Python 工具：

   ```sh
   python3 -m venv .venv
   .venv/bin/python -m pip install -r tools/requirements.txt
   .venv/bin/python tools/bridge_control.py --port /dev/cu.usbmodemXXXX
   ```

3. 让 Lofree 的目标通道进入配对状态，执行 `ble-scan`，记下地址和地址类型。
   执行 `connect-ble <键盘地址> <地址类型>` 连接键盘。
4. 执行 `trackpad-connect <妙控板地址>`，保存并启用独立的经典蓝牙妙控板连接。
   此命令不会替换或断开键盘。
5. 执行 `slot 0`，在 Mac A 蓝牙设置中连接 **ESP32-Input-Bridge-1**。
6. 短按 BOOT 或执行 `slot 1`，在 Mac B 中连接 **ESP32-Input-Bridge-2**。
7. 分别测试打字、移动、实体点击，再测试往返切换。

地址和配对密钥保存在开发板 NVS 中，不包含在此仓库里。
两个上游设备会独立自动重连；休眠设备可能需要先唤醒。

## 日常使用

短按并松开开发板的 **BOOT**（不到一秒），即可一起切换键盘和妙控板。
等待目标电脑自动连回后再操作。EN/RST/RESET 是重启按钮。
USB 用来供电和配置，不作为 USB 键鼠输出。

切换前会释放旧电脑的按键与鼠标键；切换时仍按住的键，全部松开后才会在新电脑上生效。
键盘、指针和切换释放报告依次发送，避免共享 HID 发送状态相互干扰。

## 串口命令

| 命令 | 用途 |
| --- | --- |
| `status` | 查看当前 Mac、键盘状态与报告数、独立妙控板状态与计数 |
| `ble-scan` | 扫描 BLE 设备约 15 秒 |
| `connect-ble <地址> <类型>` | 配置并连接主 BLE 键盘 |
| `trackpad-connect <地址>` | 保存并启用独立妙控板连接 |
| `slot 0` / `slot 1` | 一起切到 Mac A / B |
| `describe` | 显示主键盘的 HID 描述元数据 |
| `scan` / `devices` / `stop` | 经典蓝牙发现工具 |
| `connect <地址>` | 旧版单主设备经典蓝牙接口，双设备日常使用不需要它 |
| `disconnect` | 断开主键盘，保留独立妙控板连接 |

`TRACKPAD connections` 是妙控板上游连接次数，仅切换电脑时不应增加。
切换期间会暂停输入，接收数与转发数的差值不一定意味着无线传输错误。
部分 USB 串口适配器会在打开串口时复位板子。

## 测试

主机侧测试使用仓库内 ESP-IDF 桩层，需要 C 编译器和 Make：

```sh
make -C tests test
```

10 组测试在 macOS/Clang 下通过，覆盖双设备路由和独立 NVS 存储、重连隔离、
鼠标报告解析、按住按键/按钮切换、先释放再切换及认证事件乱序等行为。
复合 HID 描述也经过 ESP-IDF 解析器检查；上述硬件已完成现场验证。

## 当前范围

- 妙控板支持基础移动和实体点击，尚未实现多指滚动、缩放、系统手势或轻触点按模拟。
- 普通键盘输入已验证；15 字节 NKRO、媒体键转发和 BLE 键盘 Caps Lock 实体灯同步不在本版范围内。
- 独立妙控板解析器针对已测试的 Magic Trackpad 2 型号。
- 发现、配置和 Mac 配对由用户手动完成；没有 Wi-Fi 管理界面。

[docs/upstream](docs/upstream/) 保留上游原始文档，其中描述的是原始键盘/HTTP 项目。
本仓库的运行行为以本 README 为准。

2026-12-17 修改：同时连接键盘与妙控板，使用 BOOT 同步切换目标 Mac。
