# 上游键盘和鼠标电量

串口 `status` 分别显示 `BATTERY keyboard` 与 `BATTERY mouse`。
`battery` 会异步刷新两只在线 BLE 设备，并立即显示当前缓存；新读数随后独立打印。

- 连接后读取标准 Battery Service（0x180F）的 Battery Level（0x2A19）。
- 每分钟自动读取一次，同时接收电量通知。
- `level` 为设备返回的百分比，0% 是合法读数；没有数据时显示 unknown。
- `state` 区分 waiting、reading、ok、unsupported、read_failed、disconnected。
- `age_ms` 是距最后有效读数的时间，`updated_ms` 是板子启动以来的更新时间。
- 断连或读数超过三分钟时，保留最后一次读数并标记 stale，不视为当前电量。
- 更换设备会清除原设备的读数；重启不从持久存储伪造旧电量。

后台任务与蓝牙建链/身份变更共用操作锁。读取超时不会阻塞 HID 输入回调；电量读取完成事件由电量模块处理，不误触发 ESP-IDF HID 发现流程的共享信号量。

网页可调用 `battery_monitor_snapshot()` 获取两个角色独立的结构化快照。
本功能不会将一个电量值冒充两只设备的电量，也不修改下游桥接设备的默认电量显示。
当前主动读取针对 BLE 标准电量服务；Classic 设备或厂商私有电量协议需另行适配。
