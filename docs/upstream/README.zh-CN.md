# Magic Keyboard Bridge (ESP32)

[English](README.md) | **简体中文**

基于 ESP32 芯片的 **Apple 妙控键盘（Magic Keyboard）多设备蓝牙桥接器**。

将原本只能连接单台设备的 Apple Magic Keyboard，升级为支持 **3 台 Mac / 主机一键无缝切换** 的多模多设备键盘，并完美保留 macOS 原生特性（Fn/Globe 地球键、顶排 F1~F12 原生多媒体/系统控制、电量同步与 Caps Lock 实体指示灯同步）。

---

## 📖 目录

- [✨ 项目背景与解决的问题](#-项目背景与解决的问题)
- [🧩 系统架构与核心特性](#-系统架构与核心特性)
- [🛠 硬件与环境要求](#-硬件与环境要求)
- [🚀 快速开始与编译烧录](#-快速开始与编译烧录)
- [💻 使用指南（配对与切换）](#-使用指南配对与切换)
- [📡 HTTP API 接口速查](#-http-api-接口速查)
- [🖥 自建中继器管理 UI 控制台](#-自建中继器管理-ui-控制台)
- [⚡ 自动化与快捷切换集成](#-自动化与快捷切换集成)
- [🧪 单元测试](#-单元测试)
- [❓ 常见问题排查 (FAQ)](#-常见问题排查-faq)

---

## ✨ 项目背景与解决的问题

### 痛点

1. **Magic Keyboard 缺少多设备切换能力**：Apple 官方妙控键盘（特别是经典蓝牙款）没有类似罗技键盘的多设备切换按键。若要在办公 Mac、私人 Mac 或台式机之间切换，每次都必须重新插拔雷电/Lightning 线，或在系统设置中解除配对重新连接，体验极为繁琐。
2. **第三方蓝牙桥接容易丢失 macOS 原生体验**：普通 HID 转发器往往会丢失 Apple 专有协议特性（例如：Fn/Globe 地球键切换输入法失效、顶排 F1~F12 屏幕亮度/调度中心/聚焦搜索/Siri/勿扰/媒体控制/音量调节失效、系统右上角无法显示键盘真实电量、Caps Lock 键盘指示灯无法双向同步等）。
3. **多主机蓝牙抢连与唤醒冲突**：若多台 Mac 配对同一个蓝牙 MAC 地址，在设备休眠唤醒或开机时极易发生蓝牙抢连和重连冲突。

### 解决方案

本项目利用 ESP32 强大的 **经典蓝牙 (BR/EDR) + 低功耗蓝牙 (BLE) 双模共存** 与 **Wi-Fi** 能力，实现硬件级桥接与协议翻译：

- **上游 (Upstream)**：ESP32 作为 Classic Bluetooth HID Host，自动搜索、配对并稳定连接 Magic Keyboard。
- **协议转换 (Translation Engine)**：解析 Magic Keyboard 原生 9 字节/8 字节输入报告，重构为 macOS 原生支持的 11 字节扩展报告，完美保留 Apple 专属键位行为。
- **下游 (Downstream)**：ESP32 伪装成官方 BLE HID 键盘外设，注入 Apple PnP ID (VID `0x004c` / PID `0x0320`) 与 128 位 Apple 专有 HID 服务 UUID，直连 Mac。
- **三槽位物理隔离 (Multi-Slot Isolation)**：提供 3 个固定设备槽位（持久化在 NVS），每个槽位分配独立的蓝牙 MAC 地址（Slot 0 公共地址，Slot 1/2 独立静态随机 MAC），从底层彻底杜绝多主机抢连。
- **局域网 RESTful 控制**：内置轻量级 HTTP Web 服务器，在局域网内通过简单的 HTTP 请求即可完成扫描、配对及秒级设备切换，可轻松接入 Raycast、Alfred、macOS 快捷指令或物理按键。

---

## 🧩 系统架构与核心特性

```
┌─────────────────────────┐
│  Apple Magic Keyboard   │
│   (Classic BT HID Host) │
└───────────┬─────────────┘
            │ 经典蓝牙 (BR/EDR L2CAP)
            ▼
┌────────────────────────────────────────────────────────┐
│                      ESP32 Bridge                      │
│                                                        │
│  [ Classic HID Host ] ───> [ HID Report Translator ]   │
│   • 自动 PIN/SSP 配对        • 9/8-byte ➔ 11-byte 重构 │
│   • Caps Lock 灯同步 <───   • Fn/Globe 地球键解析    │
│   • 0x90 电池电量解析 ───┐   • F1~F12 macOS 功能位映射 │
│                          │                             │
│  [ Slot Manager (NVS) ]  │   [ BLE HID Device ]        │
│   • 3 槽位物理地址隔离   └──> • Battery Service (0x180F)│
│   • 活动槽位白名单过滤       • Apple PnP ID 注入       │
│                                                        │
│  [ HTTP Server (STA WiFi) ] ── 局域网 RESTful 控制 API  │
└───────────┬────────────────────────────────────────────┘
            │ BLE HID (独立 Slot 0 / 1 / 2 虚拟身份)
            ▼
┌────────────────────────────────────────────────────────┐
│        Target Host 1 / Target Host 2 / Target Host 3   │
│           (MacBook Pro / Mac mini / iMac 等)           │
└────────────────────────────────────────────────────────┘
```

### 核心特性

- **完整还原 Apple 键盘功能**：
  - **Fn / Globe（地球键）**：映射 Apple 厂商专有位（Byte 8 bit 1），macOS 完美识别 `SupportsGlobeKey=Yes`，支持单按切换输入法。
  - **顶排 F1~F12 原生多媒体**：未按 Fn 时，F1~F12 自动转换为屏幕亮度、调度中心 (Mission Control)、聚焦 (Spotlight)、听写/Siri、勿扰模式、上一曲/快退、播放暂停、下一曲/快进、静音、音量减、音量加；按住 Fn 时还原为标准 F1~F12 功能键。
  - **电池电量透传**：捕获键盘 Report ID `0x90` 电量报告，通过标准 BLE Battery Service (`0x180F`) 上报给 Mac，Mac 蓝牙与菜单栏可精准显示键盘电量。
  - **Caps Lock 双向同步**：Mac 下发 LED Output 报告后，ESP32 自动通过经典蓝牙写回妙控键盘实体指示灯。
- **无感多设备隔离切换**：
  - 采用 **三槽位独立 MAC 方案**，切换槽位时动态切换广播身份，被切掉的 Mac 不会频繁尝试重连，当前槽位的 Mac 可秒级回连。

---

## 🛠 硬件与环境要求

### 硬件

- **ESP32 开发板**：标准的 **ESP32** 芯片（如 ESP32-WROOM-32、ESP32-DevKitC 等）。
  > [!IMPORTANT]
  > 必须使用支持 **经典蓝牙 (Classic BT) + BLE 双模** 的初代 ESP32 芯片。ESP32-S2 / S3 / C3 / C6 等芯片不支持经典蓝牙，无法连接 Magic Keyboard。
- **键盘**：Apple Magic Keyboard（如 A3203 及各类经典蓝牙款妙控键盘）。
- **主机**：支持 BLE 蓝牙的 macOS 电脑（或 iPad / Windows / Linux）。

### 软件与编译环境

- **ESP-IDF**：推荐 `v5.x` 或 `v6.x`（已在 ESP-IDF 下测试通过）。
- **Python 3.8+** 与 CMake 3.16+。

---

## 🚀 快速开始与编译烧录

### 1. 获取代码

```bash
git clone https://github.com/your-username/magic-keyboard-bridge-esp32.git
cd magic-keyboard-bridge-esp32
```

### 2. 配置 Wi-Fi

板子需连接至局域网路由器以提供 HTTP 控制服务：

```bash
# 打开 ESP-IDF 图形化配置
idf.py menuconfig
```

进入 **`WiFi Control`** 菜单：
- `Router SSID`：填写您的 Wi-Fi 名称。
- `Router Password`：填写您的 Wi-Fi 密码。

> [!NOTE]
> Wi-Fi 凭据保存在本地 `sdkconfig` 中（已被 `.gitignore` 忽略），不会被提交到 Git 仓库。

### 3. 编译并烧录

将 ESP32 开发板通过 USB 接入电脑：

```bash
# 设置目标芯片为 esp32
idf.py set-target esp32

# 编译、烧录并打开串口监视器
idf.py build flash monitor
```

### 4. 获取板子 IP

烧录完成后，观察串口监视器日志：
```text
I (xxxx) httpd: Connected to "Your-WiFi-SSID", IP = 192.168.1.123 (open http://192.168.1.123 in browser)
I (xxxx) main: Ready. POST /scan/start to begin, GET /devices to list...
```
记下板子的局域网 IP（例如 `192.168.1.123`）。

---

## 💻 使用指南（配对与切换）

### 步骤一：连接 Apple Magic Keyboard（上游）

1. 将 Magic Keyboard 电源开关打开，使其进入可被发现状态。
2. 在同一局域网下的电脑终端发起扫描：
   ```bash
   curl -X POST http://192.168.1.123/scan/start
   ```
3. 等待数秒后获取扫描到的设备列表：
   ```bash
   curl http://192.168.1.123/devices
   ```
   响应示例：
   ```json
   {
     "count": 1,
     "devices": [
       {
         "bda": "4c:82:0c:1c:60:6d",
         "name": "Magic Keyboard",
         "major": "Peripheral",
         "minor": "Keyboard",
         "rssi": -52
       }
     ]
   }
   ```
4. 发起连接（填入键盘的 `bda` 地址）：
   ```bash
   curl -X POST http://192.168.1.123/connect -d '{"bda":"4c:82:0c:1c:60:6d"}'
   ```
5. 检查状态：
   ```bash
   curl http://192.168.1.123/status
   ```
   当 `state` 显示为 `"connected"` 时，代表 ESP32 已与 Magic Keyboard 成功连接。

---

### 步骤二：绑定与配对下游 Mac（三槽位配置）

系统内置 3 个槽位（`Slot 0`、`Slot 1`、`Slot 2`）。初次使用时，依次将每台 Mac 绑定到指定槽位：

#### 配对 Mac A（分配至 Slot 0）：
1. 激活空槽位 0 进入自动配对模式：
   ```bash
   curl -X POST http://192.168.1.123/slots/activate -d '{"slot":0}'
   ```
2. 在 **Mac A** 的「系统设置 -> 蓝牙」中，搜索并连接名为 **`Magic Keyboard Bridge (Slot 0)`** 的蓝牙设备，完成配对。
3. 配对成功后，ESP32 会自动将 Mac A 的蓝牙地址绑定持久化至 Slot 0。

#### 配对 Mac B（分配至 Slot 1）：
1. 激活空槽位 1：
   ```bash
   curl -X POST http://192.168.1.123/slots/activate -d '{"slot":1}'
   ```
   此时 ESP32 会断开 Mac A，并以 Slot 1 的独立 MAC 地址广播。
2. 在 **Mac B** 的「系统设置 -> 蓝牙」中连接 **`Magic Keyboard Bridge (Slot 1)`** 并完成配对。

#### 配对 Mac C（分配至 Slot 2）：
1. 同理激活 Slot 2：
   ```bash
   curl -X POST http://192.168.1.123/slots/activate -d '{"slot":2}'
   ```
2. 在 **Mac C** 上搜索连接 **`Magic Keyboard Bridge (Slot 2)`**。

---

### 步骤三：日常无缝切换设备

日常使用时，只需调用 `/slots/activate` 即可在三台电脑间任意切换：

```bash
# 切换到 Mac A (Slot 0)
curl -X POST http://192.168.1.123/slots/activate -d '{"slot":0}'

# 切换到 Mac B (Slot 1)
curl -X POST http://192.168.1.123/slots/activate -d '{"slot":1}'

# 切换到 Mac C (Slot 2)
curl -X POST http://192.168.1.123/slots/activate -d '{"slot":2}'
```

切换过程耗时约 1~2 秒，对应 Mac 将自动重连，键盘输入即刻生效。

---

## 📡 HTTP API 接口速查

所有请求/响应均为 `application/json`，详细 API 文档请查阅 [docs/api.md](docs/api.md)。

| 接口 | 方法 | 请求体示例 | 说明 |
|------|------|------------|------|
| `/scan/start` | POST | 无 | 启动经典蓝牙扫描 |
| `/scan/stop` | POST | 无 | 停止扫描 |
| `/devices` | GET | 无 | 获取扫描到的设备列表 |
| `/connect` | POST | `{"bda":"4c:82:0c:1c:60:6d"}` | 连接指定的经典蓝牙键盘 |
| `/disconnect` | POST | 无 | 断开当前上游键盘连接 |
| `/status` | GET | 无 | 查询整体状态（连接状态、电量、当前槽位等） |
| `/status/reset` | POST | 无 | 清除重置最近一次断开原因记录（恢复为 none） |
| `/slots` | GET | 无 | 获取 3 个槽位的绑定状态与当前活动槽 |
| `/slots/activate` | POST | `{"slot":1}` | 切换当前活动槽位（`0..2`，或 `-1` 解除限制） |
| `/slots/assign` | POST | `{"slot":0,"bda":"...","name":"Mac A"}` | 手动给指定槽位绑定 Mac |
| `/slots/forget` | POST | `{"slot":0}` | 清空指定槽位的绑定 |
| `/ble/disconnect` | POST | 无 | 强制断开当前下游 BLE 连接 |

---

## 🖥 自建中继器管理 UI 控制台

本项目提供的 HTTP API 全面覆盖了中继器管理的所有核心功能（设备扫描、连接/断开、多槽位切换与命名、电量/连接状态轮询等），且接口全部遵循 RESTful 规范并返回结构化 JSON。

你可以非常轻松地基于这些 API 为桥接器开发自己的**可视化管理控制台**（如：静态单页 Web 控制台、macOS 菜单栏应用、桌面端 Electron/Tauri 客户端或手机端小程序/App）。

### 1. 推荐的 UI 功能模块与 API 映射

| 功能模块 | 对应 API | 交互逻辑说明 |
|----------|----------|--------------|
| **实时状态看板** | `GET /status` | 定时轮询（如每 2~3 秒一次），实时展示：<br>• 上游 Magic Keyboard 连接状态 (`state`, `bda`, `name`)<br>• 键盘实时电量百分比 (`battery_level`) 与有效性<br>• 当前活动槽位 (`active_slot`) 与已连接 Mac 地址 (`ble_peer`)<br>• Caps Lock 大小写指示灯状态 (`keyboard_leds`) |
| **三槽位卡片与一键切换** | `GET /slots`<br>`POST /slots/activate`<br>`POST /slots/assign`<br>`POST /slots/forget` | • 渲染 3 个设备卡片（Slot 0 / 1 / 2），展示绑定的 Mac 名称与 MAC 地址；<br>• 点击卡片调用 `/slots/activate` 实现 1 秒极速切机；<br>• 提供重命名按钮调用 `/slots/assign` 修改备注名（如 "MacBook Pro 工作机"）；<br>• 提供解绑按钮调用 `/slots/forget` 清空指定槽位。 |
| **蓝牙键盘配对向导** | `POST /scan/start`<br>`GET /devices`<br>`POST /scan/stop`<br>`POST /connect` | • 点击「扫描附近键盘」调用 `/scan/start`；<br>• 轮询 `/devices` 展示扫描列表（过滤展示 `minor == "Keyboard"` 或 RSSI 强度的设备）；<br>• 点击目标设备直接调用 `/connect` 进行一键配对连接。 |
| **快捷断开 / 释放** | `POST /disconnect`<br>`POST /ble/disconnect` | 用于临时解绑经典蓝牙键盘或强制断开下游 Mac。 |

---

### 2. 极简单文件 Web UI 控制台示例 (HTML + JS)

这是一个零外部依赖的轻量静态网页示例。将其保存为本地 `index.html`，在同一局域网下用电脑/手机浏览器直接打开即可操控桥接器：

```html
<!DOCTYPE html>
<html lang="zh-CN">
<head>
  <meta charset="UTF-8" />
  <title>Magic Keyboard Bridge 控制台</title>
  <style>
    body { font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif; max-width: 600px; margin: 30px auto; padding: 0 15px; background: #f5f5f7; color: #1d1d1f; }
    .card { background: white; border-radius: 12px; padding: 18px; margin-bottom: 16px; box-shadow: 0 2px 8px rgba(0,0,0,0.06); }
    h2 { font-size: 1.1rem; margin-top: 0; border-bottom: 1px solid #eee; padding-bottom: 8px; }
    .slot-btn { display: block; width: 100%; padding: 12px; margin: 8px 0; border-radius: 8px; border: 2px solid #e5e5e7; background: #fff; text-align: left; font-size: 1rem; cursor: pointer; transition: all 0.2s; }
    .slot-btn.active { border-color: #0071e3; background: #e8f2ff; font-weight: 600; color: #0071e3; }
    .status-badge { display: inline-block; padding: 4px 8px; border-radius: 6px; font-size: 0.85rem; font-weight: 500; }
    .connected { background: #e3f9e5; color: #1b8738; }
    .disconnected { background: #ffebe9; color: #cf222e; }
    .ip-input { padding: 8px 12px; width: 60%; border-radius: 6px; border: 1px solid #ccc; font-size: 0.95rem; }
    button.action-btn { padding: 8px 16px; border-radius: 6px; background: #0071e3; color: white; border: none; cursor: pointer; }
  </style>
</head>
<body>
  <h1>⌨️ Magic Keyboard Bridge</h1>

  <div class="card">
    <label>板子 IP：</label>
    <input type="text" id="bridgeIp" class="ip-input" value="192.168.1.123" />
    <button class="action-btn" onclick="refreshAll()">连接并刷新</button>
  </div>

  <div class="card">
    <h2>📡 状态监控</h2>
    <p>键盘连接：<span id="kbState" class="status-badge disconnected">未连接</span> <span id="kbName"></span></p>
    <p>键盘电量：<b id="kbBattery">-</b>%</p>
    <p>当前活动槽位：<b id="activeSlot">-</b></p>
  </div>

  <div class="card">
    <h2>🖥 设备槽位切换</h2>
    <div id="slotsList">加载中...</div>
  </div>

  <script>
    function getBaseUrl() {
      return 'http://' + document.getElementById('bridgeIp').value.trim();
    }

    async function refreshAll() {
      const base = getBaseUrl();
      try {
        // 1. 查询整体状态
        const resStat = await fetch(`${base}/status`);
        const st = await resStat.json();
        const kbBadge = document.getElementById('kbState');
        kbBadge.textContent = st.state;
        kbBadge.className = 'status-badge ' + (st.state === 'connected' ? 'connected' : 'disconnected');
        document.getElementById('kbName').textContent = st.name ? `(${st.name})` : '';
        document.getElementById('kbBattery').textContent = st.battery_valid ? st.battery_level : 'N/A';
        document.getElementById('activeSlot').textContent = st.active_slot >= 0 ? `Slot ${st.active_slot}` : '不限 (无)';

        // 2. 查询槽位列表
        const resSlots = await fetch(`${base}/slots`);
        const slotsData = await resSlots.json();
        const container = document.getElementById('slotsList');
        container.innerHTML = '';
        slotsData.slots.forEach(s => {
          const btn = document.createElement('button');
          btn.className = 'slot-btn' + (s.index === slotsData.active_slot ? ' active' : '');
          btn.innerHTML = `<b>Slot ${s.index}:</b> ${s.name || '空槽位 (点击进入配对)'} <br><small style="color:#666">${s.bda || '未绑定 Mac'}</small>`;
          btn.onclick = () => activateSlot(s.index);
          container.appendChild(btn);
        });
      } catch (err) {
        alert('请求失败，请检查板子 IP 或网络连接：' + err);
      }
    }

    async function activateSlot(slotIndex) {
      const base = getBaseUrl();
      await fetch(`${base}/slots/activate`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ slot: slotIndex })
      });
      setTimeout(refreshAll, 500);
    }

    // 页面加载完成后初次刷新并启动轮询
    refreshAll();
    setInterval(refreshAll, 3000);
  </script>
</body>
</html>
```

---

### 3. 多平台控制台扩展思路

- **macOS 状态栏应用 (MenuBar App)**：使用 Swift / MenuBarExtra 或 Electron / Tauri 打造常驻托盘小工具，点击托盘图标弹出槽位列表与实时电量，一键切换。
- **Raycast 扩展插件**：开发基于 Raycast React SDK 的轻量扩展，呼出 Raycast 直接回车切换目标 Mac。
- **HomeKit / Home Assistant 集成**：将 HTTP API 包装为虚拟开关实体，通过智能家居自动化或 Siri 语音控制切换工作台键盘目标。

---

## ⚡ 自动化与快捷切换集成

为了实现像罗技键盘一样快捷的一键切换，推荐配合以下工具使用：

### 1. 终端 / 命令行 Alias（添加到 `~/.zshrc`）

```bash
BRIDGE_IP="192.168.1.123"
alias kb1="curl -s -X POST http://$BRIDGE_IP/slots/activate -d '{\"slot\":0}' > /dev/null && echo 'Switched to Mac 1'"
alias kb2="curl -s -X POST http://$BRIDGE_IP/slots/activate -d '{\"slot\":1}' > /dev/null && echo 'Switched to Mac 2'"
alias kb3="curl -s -X POST http://$BRIDGE_IP/slots/activate -d '{\"slot\":2}' > /dev/null && echo 'Switched to Mac 3'"
alias kbstat="curl -s http://$BRIDGE_IP/status"
```

### 2. Raycast / Alfred 脚本命令 (Script Commands)

编写简单的 Bash 脚本，赋予全局快捷键（如 `Ctrl + 1`, `Ctrl + 2`, `Ctrl + 3`）：

```bash
#!/bin/bash

# Required parameters:
# @raycast.schemaVersion 1
# @raycast.title Switch Keyboard to Slot 0
# @raycast.mode compact

curl -s -X POST http://192.168.1.123/slots/activate -d '{"slot":0}'
echo "Switched to Slot 0"
```

### 3. macOS 快捷指令 (Shortcuts App)

创建快捷指令，添加「获取 URL 内容」动作：
- URL: `http://192.168.1.123/slots/activate`
- 方法: `POST`
- 请求体 (JSON): `{"slot": 1}`
- 可直接固定在 macOS 顶部菜单栏或绑定触控栏/快捷键。

---

## 🧪 单元测试

本项目包含完整的本地单元测试模块（`tests/`），涵盖：
- `keyboard_report_test`：验证 8/9 字节到 11 字节报告转换、F1~F12 顶排键映射、Fn/Globe 状态、电量解码及 LED 解码；
- `target_store_test`：验证 NVS 槽位增删改查、快照及活动槽位逻辑；
- `ble_hid_test`、`bt_conn_test`、`bt_scan_test`、`http_server_test`：通过本地 Mock 验证蓝牙状态机与 HTTP API 解析。

在主机终端直接执行：

```bash
cd tests
make test
```

---

## ❓ 常见问题排查 (FAQ)

### Q1: 为什么搜索不到 Magic Keyboard？
- 请确保 Magic Keyboard 没有被其他 Mac/iPad 直连占用。可先关闭 Magic Keyboard 开关，再打开以进入可配对广播模式。
- 调用 `POST /scan/start` 后等待 3~5 秒，再调用 `GET /devices` 查看。

### Q2: 为什么不能使用 ESP32-S3 或 ESP32-C3？
- Apple Magic Keyboard 原生采用 **经典蓝牙 (Classic Bluetooth / BR/EDR)** 协议，而非 BLE 广播。ESP32-S3 / C3 / C6 等芯片在硬件上仅支持 BLE，不支持经典蓝牙 Host 模式。因此必须使用标准 ESP32 芯片。

### Q3: 切换槽位后，目标 Mac 为什么需要 1~2 秒才响应？
- ESP32 在切换槽位时会更新本地 BLE 广播身份并断开旧连接。目标 Mac 发现可用广播后发起重连与安全认证，通常耗时 1~2 秒，属于 BLE 正常重连时延。

### Q4: 切换 Wi-Fi 网络后无法访问 HTTP API？
- 重新运行 `idf.py menuconfig` 修改 `WiFi Control` 中的 SSID 与密码，重新编译烧录；或通过串口查看新分配的 IP 地址。

### Q5: 遇到偶尔断连时，如何在 Mac 系统查看蓝牙断连原因与日志？
- **方法 1（最简单）：通过桥接器 Web 状态接口查看**
  - 在 Mac 浏览器直接访问 `http://<板子IP>/status`，返回的 JSON 包含了最近一次断开原因：
    ```json
    {
      "ble_connected": true,
      "last_disconnect_reason": "0x08 (Connection Timeout)"
    }
    ```
- **方法 2：在 Mac 终端查看 macOS 蓝牙底层系统日志**
  - 打开 Mac 终端（Terminal），执行以下命令回溯最近 1 天内的蓝牙断连与错误码记录：
    ```bash
    # 查看过去 1 天内蓝牙断连相关的系统日志及 reason 错误码
    log show --predicate 'process == "bluetoothd" AND eventMessage contains "reason"' --last 1d --info
    ```
- **常见错误代码解读**：
  - `0x08 (Connection Timeout)`：链路监督超时。通常由 2.4GHz 射频丢包或 Wi-Fi 突发干扰引起（本项目已默认配置 Apple 推荐的 6 秒超时参数与 Wi-Fi Modem Sleep 来抵御此问题）。
  - `0x13 (Remote User Terminated)`：Mac 端主动断开（如 Mac 锁屏息屏、系统休眠或手动关闭了蓝牙，属于正常节能行为）。
  - `0x16 (Local Host Terminated)`：ESP32 侧主动断开（如在控制台点击了切换槽位）。
  - `0x22 (LMP Response Timeout)`：链路层控制过程响应超时。通常是 ESP32 同时跑「经典蓝牙(连键盘) + BLE(连 Mac) + WiFi STA」时，BLE 连接间隔过紧导致射频被挤占、Mac 等不到链路层响应而主动断开。已通过放宽 BLE 连接间隔（15~30ms、延迟 2）降低射频占空比来缓解。

---

## 📄 开源许可证

本项目基于 [Apache 2.0 License](LICENSE) 开源。
