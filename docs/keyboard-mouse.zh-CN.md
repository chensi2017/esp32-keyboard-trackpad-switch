# Lofree 键盘 + MAUS 鼠标切换

在原有双 Mac 桥接基础上，可用 BLE 鼠标替换 Classic Magic Trackpad。
键盘、鼠标各有独立上游连接；MAUS 侧键按下再松开，或 BOOT 短按，均可一起切换到另一台 Mac，两个输入设备无需重新配对。
侧键切换仅匹配当前独立连接的 `Maus@LOFREE`，不会把 Lofree 键盘的输入当成切换命令。
固件根据这只 MAUS 实测的 ID 2、8 字节零值报告触发切换，并以 700 毫秒间隔抑制重复通知。
切换由控制任务异步执行，HID 接收回调只投递请求。侧键原来的快捷键报告不转发给 Mac。

## 配置

先烧录当前源码编译的固件（仓库原有 `firmware/keyboard-trackpad-bridge.bin` 是旧的触控板版本）。
通过 `tools/bridge_control.py` 打开串口控制台：

```sh
python3 tools/bridge_control.py --port /dev/cu.usbmodemXXXX
```

保留已配对的 Lofree 键盘，将鼠标与其他电脑断开，并进入蓝牙配对模式。控制台命令：

```text
trackpad-off
ble-scan
pointer-connect-ble <扫描到的鼠标地址> <地址类型>
status
```

`trackpad-off` 关闭旧的独立指针连接，不影响键盘。连接尚在建立时应等待连接完成再关闭。
`pointer-connect-ble` 只替换指针目标，不要用 `connect-ble`，后者配置的是键盘。
地址和地址类型使用实际扫描结果，不要照搬别人的地址。
配对信息和目标保存在板子的 NVS，重启会自动连接。

## 功能与验证

鼠标从实际 HID Report Map 解析相对 X/Y、最多五个按键、滚轮和水平滚动。
只转发描述符中声明的相对轴；不支持绝对定位、厂商自定义手势或鼠标配置软件。
实际按键功能仍取决于 macOS 和鼠标本身。

在 Mac A、Mac B 分别测试键盘输入、鼠标移动、左右点击、滚轮，以及 BOOT 往返切换。
从旧的触控板固件升级时，macOS 可能缓存旧的两按键、无滚轮描述符，表现为移动和点击正常但滚轮无效。
这时在两台 Mac 上分别忽略对应的 ESP32 桥接设备，再重新配对，使系统读取新版描述符。
仅删除 Mac 与 ESP32 的配对，保留键盘和鼠标与 ESP32 的连接。

高频鼠标报告由独立任务排队转发，避免 HID 接收事件与 GATT 完成事件相互阻塞。
BOOT 切换会释放旧 Mac 的键盘和鼠标，并废弃旧通道积压的输入。
队列过载时释放两个设备后恢复，避免遗漏释放事件造成按键卡住。

单元测试：

```sh
make -C tests test
```

设备名称和报告描述符兼容性依赖具体硬件；测试通过不替代双 Mac 实机验证。
