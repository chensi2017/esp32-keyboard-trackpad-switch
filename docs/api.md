# Magic Keyboard Bridge - HTTP API 文档

板子以 STA 模式连接家里的路由器，和电脑处于同一局域网。连上后日志会打印板子 IP，电脑浏览器访问 `http://<板子IP>` 即可调用以下接口。

所有接口返回 `application/json`。JSON 解析采用容错写法，字段值可以带引号（标准 JSON）也可以不带，也支持 `bda=4c:82:0c:1c:60:6d` 这类表单写法。

---

## POST /scan/start

开始经典蓝牙扫描（会自动清空上一次的扫描结果）。

**请求体**：无

**成功响应**：`200 OK`

```json
{
  "status": "scanning"
}
```

**失败响应**：

```json
{
  "status": "error",
  "code": "ESP_ERR_xxx"
}
```

`code` 为 ESP-IDF 错误名，如 `ESP_ERR_INVALID_STATE`。

---

## POST /scan/stop

停止扫描。

**请求体**：无

**成功响应**：`200 OK`

```json
{
  "status": "stopped"
}
```

**失败响应**：同 `/scan/start`，`status` 为 `error`。

---

## GET /devices

返回扫描到的设备列表。

**请求体**：无

**成功响应**：`200 OK`

```json
{
  "count": 2,
  "devices": [
    {
      "bda": "4c:82:0c:1c:60:6d",
      "name": "Magic Keyboard",
      "major": "Peripheral",
      "minor": "Keyboard",
      "srvc": "",
      "rssi": -52
    },
    {
      "bda": "ac:12:3f:88:12:34",
      "name": "",
      "major": "Phone",
      "minor": "",
      "srvc": "Audio+Telephony",
      "rssi": -70
    }
  ]
}
```

**字段说明**：

| 字段 | 类型 | 说明 |
|------|------|------|
| `count` | number | 设备总数 |
| `devices[].bda` | string | 蓝牙地址，格式 `aa:bb:cc:dd:ee:ff` |
| `devices[].name` | string | 设备名（未获取到名字则为空串） |
| `devices[].major` | string | 主类别，如 `Phone` / `Computer` / `Peripheral` |
| `devices[].minor` | string | 子类别，如键盘显示 `Keyboard` |
| `devices[].srvc` | string | 服务类别，多个用 `+` 连接 |
| `devices[].rssi` | number | 信号强度（dBm），通常 -40 ~ -90；**可选字段**，未获取到 RSSI 时省略 |

`major` / `minor` / `srvc` 在设备未上报 Class of Device 时为空串。

---

## POST /connect

发起经典蓝牙连接（先停止扫描，再做配对，全程无需人工干预）。

**请求体**：

```json
{
  "bda": "aa:bb:cc:dd:ee:ff"
}
```

**成功响应**（连接动作已发出，是否成功要看 `/status`）：

```json
{
  "status": "connecting",
  "bda": "aa:bb:cc:dd:ee:ff"
}
```

**失败响应**：

```json
{
  "status": "error",
  "code": "missing bda"
}
```

| 错误码 | 说明 |
|--------|------|
| `bad_request` | 请求体缺失或超过缓冲区上限 |
| `missing bda` | 请求体中没有 `bda` 字段 |
| `invalid bda` | `bda` 地址格式非法 |
| 其它 | ESP-IDF 错误名，如 `ESP_ERR_INVALID_STATE` |

---

## POST /disconnect

断开当前经典蓝牙连接（没有连接则无操作）。

**请求体**：无

**成功响应**：`200 OK`

```json
{
  "status": "disconnected"
}
```

---

## GET /status

查询当前整体状态：上游经典键盘连接 + 下游 BLE 键盘 + 活动槽位。

**请求体**：无

**成功响应**：`200 OK`

```json
{
  "state": "connected",
  "bda": "4c:82:0c:1c:60:6d",
  "name": "Magic Keyboard",
  "active_slot": 1,
  "ble_connected": true,
  "ble_peer": "f8:ff:c2:11:22:33",
  "last_disconnect_reason": "0x08 (Connection Timeout)",
  "battery_valid": true,
  "battery_level": 85,
  "battery_flags": 0,
  "keyboard_leds": 0
}
```

**字段说明**：

| 字段 | 类型 | 说明 |
|------|------|------|
| `state` | string | 经典键盘连接状态：`idle` / `connecting` / `connected` / `disconnected` |
| `bda` | string | 正在连接/已连接的经典键盘地址 |
| `name` | string | 已连接设备的可读名字（查不到则为空串） |
| `active_slot` | number | 当前活动槽位，`-1` = 不限制，`0..2` = 具体槽位 |
| `ble_connected` | boolean | 下游 BLE 是否已连接：`true` / `false` |
| `ble_peer` | string | 已连接的 Mac 的 BLE 地址（未连接为空串） |
| `last_disconnect_reason` | string | 最近一次 BLE 断开原因（如 `0x08 (Connection Timeout)`，未断开过为 `none`） |
| `battery_valid` | boolean | 电池信息是否有效：`true` / `false` |
| `battery_level` | number | 电池电量百分比（0-100） |
| `battery_flags` | number | 电池标志（位掩码） |
| `keyboard_leds` | number | 键盘 LED 状态位（位掩码，Bit0=Caps Lock 等） |

**异常响应**（内部状态取不到时）：`200 OK`

```json
{
  "state": "unknown"
}
```

---

## POST /status/reset

清除并重置 BLE 最近一次断开原因记录（恢复为 `none`）。

**请求体**：无

**成功响应**：`200 OK`

```json
{
  "status": "ok",
  "last_disconnect_reason": "none"
}
```

---

## GET /slots

列出三个下游 Mac 槽位 + 当前活动槽。

**请求体**：无

**成功响应**：`200 OK`

```json
{
  "active_slot": 1,
  "slots": [
    {
      "index": 0,
      "name": "Mac A",
      "bda": "f8:ff:c2:11:22:33",
      "occupied": true
    },
    {
      "index": 1,
      "name": "",
      "bda": "",
      "occupied": false
    },
    {
      "index": 2,
      "name": "",
      "bda": "",
      "occupied": false
    }
  ]
}
```

**字段说明**：

| 字段 | 类型 | 说明 |
|------|------|------|
| `active_slot` | number | 当前活动槽位，`-1` = 不限制 |
| `slots[].index` | number | 槽位序号 `0..2` |
| `slots[].name` | string | 绑定的 Mac 名字（空槽为空串） |
| `slots[].bda` | string | 绑定的 Mac 的 BLE 地址（空槽为空串） |
| `slots[].occupied` | boolean | 是否已绑定：`true` / `false` |

---

## POST /slots/activate

切换活动槽位。

**请求体**：

```json
{
  "slot": 1
}
```

`slot` 取值：
- `-1`：不限（任意 Mac 可连接配对）
- `0..2`：限定到指定槽位（槽位为空 → 配对模式，第一台连上的 Mac 自动绑定；槽位已绑定 → 白名单只放行该 Mac，并断开当前其它 Mac）

**成功响应**：`200 OK`

```json
{
  "status": "ok",
  "active_slot": 1,
  "occupied": true,
  "bda": "f8:ff:c2:11:22:33",
  "note": "target Mac should reconnect"
}
```

- `occupied` 为 `false`（配对模式）时 `note` 为 `"pairing mode: connect the new Mac"`。
- `bda` 为该槽位绑定的地址，空槽为空串。

**失败响应**：

```json
{
  "status": "error",
  "code": "invalid slot"
}
```

| 错误码 | 说明 |
|--------|------|
| `bad_request` | 请求体缺失或超过缓冲区上限 |
| `missing slot` | 请求体中没有 `slot` 字段 |
| `invalid slot` | `slot` 不在 `-1..2` 范围内 |
| `store failed` | 写 NVS 存储失败 |

---

## POST /slots/assign

手动绑定一台 Mac 到指定槽位。

**请求体**：

```json
{
  "slot": 2,
  "bda": "f8:ff:c2:11:22:33",
  "name": "Mac Book Pro"
}
```

`name` 可选，省略时自动生成为 `"Mac <bda>"`。

**成功响应**：`200 OK`

```json
{
  "status": "ok",
  "slot": 2,
  "bda": "f8:ff:c2:11:22:33",
  "name": "Mac Book Pro"
}
```

**失败响应**：

| 错误码 | 说明 |
|--------|------|
| `bad_request` | 请求体缺失或超过缓冲区上限 |
| `missing slot` | 请求体中没有 `slot` 字段 |
| `invalid slot` | `slot` 不在 `0..2` 范围内 |
| `missing bda` | 请求体中没有 `bda` 字段 |
| `store failed` | 写 NVS 存储失败 |

---

## POST /slots/forget

清空指定槽位。

**请求体**：

```json
{
  "slot": 2
}
```

**成功响应**：`200 OK`

```json
{
  "status": "ok",
  "slot": 2,
  "active_cleared": false
}
```

`active_cleared`：被清掉的槽位是否为当前活动槽。为 `true` 时表示已同时放开连接限制（当前没有活动目标）。

**失败响应**：同 `/slots/assign`（`bad_request` / `missing slot` / `invalid slot` / `store failed`）。

---

## POST /ble/disconnect

强制断开当前连接的 Mac（下游 BLE 连接），空出唯一的 BLE 槽位。

**请求体**：无

**成功响应**：`200 OK`

```json
{
  "status": "disconnecting"
}
```

**失败响应**：

```json
{
  "status": "error",
  "code": "ESP_ERR_xxx"
}
```

---

## 通用说明

- 基础 URL：`http://<板子IP>`
- 所有请求/响应均为 `application/json`
- 解析容错：字段值支持带引号（`{"bda":"4c:82:0c:1c:60:6d"}`）或不带引号（`{"bda": 4c:82:0c:1c:60:6d}`）以及表单写法（`bda=4c:82:0c:1c:60:6d`）
- 地址格式统一为 `aa:bb:cc:dd:ee:ff`（小写十六进制，冒号分隔）
