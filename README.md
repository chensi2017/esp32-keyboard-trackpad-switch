# Magic Keyboard Bridge (ESP32)

**English** | [简体中文](README.zh-CN.md)

An ESP32-based **multi-device Bluetooth bridge for the Apple Magic Keyboard**.

It upgrades an Apple Magic Keyboard that normally connects to only one device into a multi-mode keyboard capable of seamless, one-click switching among **three Macs or other hosts**, while preserving native macOS features such as the Fn/Globe key, native media and system controls on the F1–F12 row, battery reporting, and bidirectional synchronization of the physical Caps Lock indicator.

---

## 📖 Table of Contents

- [✨ Background and Problems Solved](#-background-and-problems-solved)
- [🧩 Architecture and Key Features](#-architecture-and-key-features)
- [🛠 Hardware and Environment Requirements](#-hardware-and-environment-requirements)
- [🚀 Quick Start: Build and Flash](#-quick-start-build-and-flash)
- [💻 Usage: Pairing and Switching](#-usage-pairing-and-switching)
- [📡 HTTP API Quick Reference](#-http-api-quick-reference)
- [🖥 Build Your Own Bridge Management UI](#-build-your-own-bridge-management-ui)
- [⚡ Automation and Quick-Switch Integrations](#-automation-and-quick-switch-integrations)
- [🧪 Unit Tests](#-unit-tests)
- [❓ Troubleshooting (FAQ)](#-troubleshooting-faq)

---

## ✨ Background and Problems Solved

### Pain Points

1. **The Magic Keyboard lacks multi-device switching:** Apple's Magic Keyboard—especially the classic Bluetooth models—does not provide device-switching keys like many Logitech keyboards. Switching between a work Mac, personal Mac, or desktop otherwise requires reconnecting the Lightning cable or removing and pairing the keyboard again in System Settings.
2. **Third-party Bluetooth bridges often lose native macOS behavior:** Generic HID forwarders commonly omit Apple-specific protocol features. The Fn/Globe key may no longer switch input sources; the F1–F12 row may lose brightness, Mission Control, Spotlight, Siri, Do Not Disturb, media, and volume controls; macOS may not show the keyboard's actual battery level; and the physical Caps Lock LED may no longer stay synchronized.
3. **Multiple hosts compete to reconnect and wake:** If several Macs are paired with the same Bluetooth MAC address, waking or starting them can cause connection races and repeated reconnection conflicts.

### Solution

This project uses the ESP32's **Classic Bluetooth (BR/EDR) + Bluetooth Low Energy (BLE) dual-mode coexistence** and **Wi-Fi** capabilities to implement a hardware bridge and protocol translator:

- **Upstream:** The ESP32 acts as a Classic Bluetooth HID host that automatically discovers, pairs with, and maintains a stable connection to the Magic Keyboard.
- **Translation engine:** It parses the Magic Keyboard's native 9-byte/8-byte input reports and reconstructs them as 11-byte extended reports supported natively by macOS, preserving Apple-specific key behavior.
- **Downstream:** The ESP32 presents itself as an official BLE HID keyboard, exposing the Apple PnP ID (VID `0x004c` / PID `0x0320`) and Apple's proprietary 128-bit HID service UUID for direct connection to a Mac.
- **Multi-slot isolation:** Three persistent device slots are stored in NVS. Each slot uses a separate Bluetooth MAC address (a public address for Slot 0 and independent static random addresses for Slots 1 and 2), preventing hosts from competing for the same connection at the Bluetooth layer.
- **LAN REST control:** A lightweight HTTP server provides scanning, pairing, and near-instant device switching through simple LAN requests, making integration with Raycast, Alfred, macOS Shortcuts, or physical buttons straightforward.

---

## 🧩 Architecture and Key Features

```
┌─────────────────────────┐
│  Apple Magic Keyboard   │
│  (Classic BT HID Device)│
└───────────┬─────────────┘
            │ Classic Bluetooth (BR/EDR L2CAP)
            ▼
┌────────────────────────────────────────────────────────┐
│                      ESP32 Bridge                      │
│                                                        │
│  [ Classic HID Host ] ───> [ HID Report Translator ]   │
│   • Automatic PIN/SSP pairing  • 9/8-byte ➔ 11-byte    │
│   • Caps Lock LED sync <─────  • Fn/Globe parsing      │
│   • 0x90 battery parsing ───┐  • F1–F12 macOS mapping  │
│                             │                          │
│  [ Slot Manager (NVS) ]     │  [ BLE HID Device ]      │
│   • 3 isolated MAC slots    └─> • Battery Service      │
│   • Active-slot allowlist       • Apple PnP ID         │
│                                                        │
│  [ HTTP Server (STA Wi-Fi) ] ── LAN REST control API   │
└───────────┬────────────────────────────────────────────┘
            │ BLE HID (separate Slot 0 / 1 / 2 identity)
            ▼
┌────────────────────────────────────────────────────────┐
│        Target Host 1 / Target Host 2 / Target Host 3   │
│             (MacBook Pro / Mac mini / iMac, etc.)      │
└────────────────────────────────────────────────────────┘
```

### Key Features

- **Complete Apple keyboard functionality:**
  - **Fn / Globe:** Maps the Apple vendor-specific bit (Byte 8, bit 1). macOS correctly detects `SupportsGlobeKey=Yes`, allowing a single press to switch input sources.
  - **Native media controls on the F1–F12 row:** Without Fn held, F1–F12 are translated into display brightness, Mission Control, Spotlight, Dictation/Siri, Do Not Disturb, previous/rewind, play/pause, next/fast-forward, mute, volume down, and volume up. Holding Fn restores standard F1–F12 behavior.
  - **Battery-level forwarding:** Captures battery Report ID `0x90` from the keyboard and publishes it to the Mac through the standard BLE Battery Service (`0x180F`), allowing macOS Bluetooth settings and the menu bar to display the keyboard's actual charge level.
  - **Bidirectional Caps Lock synchronization:** When the Mac sends an LED output report, the ESP32 writes it back to the Magic Keyboard over Classic Bluetooth to update the physical indicator.
- **Seamless, isolated multi-device switching:**
  - Uses **three independent slot MAC addresses**. Switching slots dynamically changes the advertised identity, so inactive Macs do not repeatedly try to reconnect and the active Mac can reconnect within seconds.

---

## 🛠 Hardware and Environment Requirements

### Hardware

- **ESP32 development board:** A board based on the original **ESP32** chip, such as the ESP32-WROOM-32 or ESP32-DevKitC.
  > [!IMPORTANT]
  > You must use an original ESP32 with **Classic Bluetooth + BLE dual-mode support**. The ESP32-S2, S3, C3, C6, and similar chips do not support Classic Bluetooth and therefore cannot connect to the Magic Keyboard.
- **Keyboard:** An Apple Magic Keyboard, such as the A3203 or another classic Bluetooth model.
- **Host:** A macOS computer with BLE support, or an iPad, Windows PC, or Linux host.

### Software and Build Environment

- **ESP-IDF:** `v5.x` or `v6.x` is recommended and has been tested with this project.
- **Python 3.8+** and CMake 3.16+.

---

## 🚀 Quick Start: Build and Flash

### 1. Clone the Repository

```bash
git clone https://github.com/your-username/magic-keyboard-bridge-esp32.git
cd magic-keyboard-bridge-esp32
```

### 2. Configure Wi-Fi

The board must connect to a LAN router to provide the HTTP control service:

```bash
# Open the ESP-IDF configuration UI
idf.py menuconfig
```

Open the **`WiFi Control`** menu:

- `Router SSID`: Enter your Wi-Fi network name.
- `Router Password`: Enter your Wi-Fi password.

> [!NOTE]
> Wi-Fi credentials are stored locally in `sdkconfig`, which is excluded by `.gitignore`, and will not be committed to the Git repository.

### 3. Build and Flash

Connect the ESP32 development board to your computer over USB:

```bash
# Set the target chip to ESP32
idf.py set-target esp32

# Build, flash, and open the serial monitor
idf.py build flash monitor
```

### 4. Find the Board's IP Address

After flashing, watch the serial monitor output:

```text
I (xxxx) httpd: Connected to "Your-WiFi-SSID", IP = 192.168.1.123 (open http://192.168.1.123 in browser)
I (xxxx) main: Ready. POST /scan/start to begin, GET /devices to list...
```

Note the board's LAN IP address, such as `192.168.1.123`.

---

## 💻 Usage: Pairing and Switching

### Step 1: Connect the Apple Magic Keyboard (Upstream)

1. Turn on the Magic Keyboard and make sure it is discoverable.
2. From a terminal on a computer connected to the same LAN, start a scan:

   ```bash
   curl -X POST http://192.168.1.123/scan/start
   ```

3. Wait a few seconds, then retrieve the discovered device list:

   ```bash
   curl http://192.168.1.123/devices
   ```

   Example response:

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

4. Connect using the keyboard's `bda` address:

   ```bash
   curl -X POST http://192.168.1.123/connect -d '{"bda":"4c:82:0c:1c:60:6d"}'
   ```

5. Check the connection status:

   ```bash
   curl http://192.168.1.123/status
   ```

   When `state` is `"connected"`, the ESP32 is successfully connected to the Magic Keyboard.

---

### Step 2: Assign and Pair Downstream Macs (Three-Slot Setup)

The system provides three slots: `Slot 0`, `Slot 1`, and `Slot 2`. During initial setup, assign each Mac to one slot.

#### Pair Mac A with Slot 0

1. Activate empty Slot 0 to enter automatic pairing mode:

   ```bash
   curl -X POST http://192.168.1.123/slots/activate -d '{"slot":0}'
   ```

2. On **Mac A**, open **System Settings → Bluetooth**, find **`Magic Keyboard Bridge (Slot 0)`**, and connect to it.
3. After pairing succeeds, the ESP32 automatically binds and persists Mac A's Bluetooth address in Slot 0.

#### Pair Mac B with Slot 1

1. Activate empty Slot 1:

   ```bash
   curl -X POST http://192.168.1.123/slots/activate -d '{"slot":1}'
   ```

   The ESP32 disconnects Mac A and begins advertising with Slot 1's independent MAC address.
2. On **Mac B**, connect to **`Magic Keyboard Bridge (Slot 1)`** in Bluetooth settings and complete pairing.

#### Pair Mac C with Slot 2

1. Activate Slot 2 in the same way:

   ```bash
   curl -X POST http://192.168.1.123/slots/activate -d '{"slot":2}'
   ```

2. On **Mac C**, find and connect to **`Magic Keyboard Bridge (Slot 2)`**.

---

### Step 3: Seamlessly Switch Devices

For everyday use, call `/slots/activate` to switch among the three computers:

```bash
# Switch to Mac A (Slot 0)
curl -X POST http://192.168.1.123/slots/activate -d '{"slot":0}'

# Switch to Mac B (Slot 1)
curl -X POST http://192.168.1.123/slots/activate -d '{"slot":1}'

# Switch to Mac C (Slot 2)
curl -X POST http://192.168.1.123/slots/activate -d '{"slot":2}'
```

Switching takes approximately one to two seconds. The selected Mac reconnects automatically, and keyboard input becomes available immediately afterward.

---

## 📡 HTTP API Quick Reference

All requests and responses use `application/json`. See [docs/api.md](docs/api.md) for detailed API documentation.

| Endpoint | Method | Example Request Body | Description |
|----------|--------|----------------------|-------------|
| `/scan/start` | POST | None | Start a Classic Bluetooth scan |
| `/scan/stop` | POST | None | Stop scanning |
| `/devices` | GET | None | List discovered devices |
| `/connect` | POST | `{"bda":"4c:82:0c:1c:60:6d"}` | Connect to a specified Classic Bluetooth keyboard |
| `/disconnect` | POST | None | Disconnect the current upstream keyboard |
| `/status` | GET | None | Get overall status, including connection state, battery level, and active slot |
| `/status/reset` | POST | None | Clear the last disconnect reason and reset it to `none` |
| `/slots` | GET | None | Get binding information for all three slots and the active slot |
| `/slots/activate` | POST | `{"slot":1}` | Switch the active slot (`0..2`, or `-1` to disable filtering) |
| `/slots/assign` | POST | `{"slot":0,"bda":"...","name":"Mac A"}` | Manually bind a Mac to a slot |
| `/slots/forget` | POST | `{"slot":0}` | Clear a slot's binding |
| `/ble/disconnect` | POST | None | Force-disconnect the current downstream BLE connection |

---

## 🖥 Build Your Own Bridge Management UI

The HTTP API covers all core bridge-management functions, including device discovery, connection and disconnection, multi-slot switching and naming, and battery and connection-status polling. Every endpoint follows REST conventions and returns structured JSON.

You can use these APIs to build your own **visual management console**, such as a static single-page web app, a macOS menu-bar app, an Electron or Tauri desktop client, or a mobile app.

### 1. Suggested UI Modules and API Mapping

| UI Module | API | Interaction Details |
|-----------|-----|---------------------|
| **Live status dashboard** | `GET /status` | Poll every 2–3 seconds to display:<br>• Upstream Magic Keyboard state (`state`, `bda`, `name`)<br>• Live battery percentage (`battery_level`) and validity<br>• Active slot (`active_slot`) and connected Mac address (`ble_peer`)<br>• Caps Lock LED state (`keyboard_leds`) |
| **Three slot cards and one-click switching** | `GET /slots`<br>`POST /slots/activate`<br>`POST /slots/assign`<br>`POST /slots/forget` | • Render three device cards (Slot 0 / 1 / 2) with the bound Mac name and MAC address.<br>• Call `/slots/activate` when a card is selected to switch hosts in about one second.<br>• Use `/slots/assign` to edit a display name such as “Work MacBook Pro.”<br>• Use `/slots/forget` to clear a slot. |
| **Bluetooth keyboard pairing wizard** | `POST /scan/start`<br>`GET /devices`<br>`POST /scan/stop`<br>`POST /connect` | • Call `/scan/start` when the user selects “Scan for nearby keyboards.”<br>• Poll `/devices` and display results, optionally filtering on `minor == "Keyboard"` or RSSI.<br>• Call `/connect` when the user selects a device. |
| **Quick disconnect / release** | `POST /disconnect`<br>`POST /ble/disconnect` | Temporarily disconnect the Classic Bluetooth keyboard or force-disconnect the downstream Mac. |

---

### 2. Minimal Single-File Web Console Example (HTML + JS)

The following lightweight static page has no external dependencies. Save it as `index.html` and open it in a desktop or mobile browser on the same LAN to control the bridge:

```html
<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8" />
  <title>Magic Keyboard Bridge Console</title>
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
    <label>Board IP:</label>
    <input type="text" id="bridgeIp" class="ip-input" value="192.168.1.123" />
    <button class="action-btn" onclick="refreshAll()">Connect and Refresh</button>
  </div>

  <div class="card">
    <h2>📡 Status</h2>
    <p>Keyboard: <span id="kbState" class="status-badge disconnected">Disconnected</span> <span id="kbName"></span></p>
    <p>Keyboard battery: <b id="kbBattery">-</b>%</p>
    <p>Active slot: <b id="activeSlot">-</b></p>
  </div>

  <div class="card">
    <h2>🖥 Device Slots</h2>
    <div id="slotsList">Loading...</div>
  </div>

  <script>
    function getBaseUrl() {
      return 'http://' + document.getElementById('bridgeIp').value.trim();
    }

    async function refreshAll() {
      const base = getBaseUrl();
      try {
        // 1. Get overall status
        const resStat = await fetch(`${base}/status`);
        const st = await resStat.json();
        const kbBadge = document.getElementById('kbState');
        kbBadge.textContent = st.state;
        kbBadge.className = 'status-badge ' + (st.state === 'connected' ? 'connected' : 'disconnected');
        document.getElementById('kbName').textContent = st.name ? `(${st.name})` : '';
        document.getElementById('kbBattery').textContent = st.battery_valid ? st.battery_level : 'N/A';
        document.getElementById('activeSlot').textContent = st.active_slot >= 0 ? `Slot ${st.active_slot}` : 'Any (none)';

        // 2. Get the slot list
        const resSlots = await fetch(`${base}/slots`);
        const slotsData = await resSlots.json();
        const container = document.getElementById('slotsList');
        container.innerHTML = '';
        slotsData.slots.forEach(s => {
          const btn = document.createElement('button');
          btn.className = 'slot-btn' + (s.index === slotsData.active_slot ? ' active' : '');
          btn.innerHTML = `<b>Slot ${s.index}:</b> ${s.name || 'Empty slot (select to pair)'} <br><small style="color:#666">${s.bda || 'No Mac assigned'}</small>`;
          btn.onclick = () => activateSlot(s.index);
          container.appendChild(btn);
        });
      } catch (err) {
        alert('Request failed. Check the board IP address and network connection: ' + err);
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

    // Refresh once on load, then start polling
    refreshAll();
    setInterval(refreshAll, 3000);
  </script>
</body>
</html>
```

---

### 3. Ideas for Multi-Platform Consoles

- **macOS menu-bar app:** Build a persistent menu-bar utility with Swift/MenuBarExtra, Electron, or Tauri. Display the slot list and live battery level, and switch hosts with one click.
- **Raycast extension:** Build a lightweight extension with the Raycast React SDK to select a target Mac directly from Raycast.
- **HomeKit / Home Assistant integration:** Wrap the HTTP API as virtual switch entities and use home automation or Siri voice commands to change the keyboard's target host.

---

## ⚡ Automation and Quick-Switch Integrations

For Logitech-style one-touch switching, integrate the bridge with one of the following tools.

### 1. Terminal / Shell Aliases (Add to `~/.zshrc`)

```bash
BRIDGE_IP="192.168.1.123"
alias kb1="curl -s -X POST http://$BRIDGE_IP/slots/activate -d '{\"slot\":0}' > /dev/null && echo 'Switched to Mac 1'"
alias kb2="curl -s -X POST http://$BRIDGE_IP/slots/activate -d '{\"slot\":1}' > /dev/null && echo 'Switched to Mac 2'"
alias kb3="curl -s -X POST http://$BRIDGE_IP/slots/activate -d '{\"slot\":2}' > /dev/null && echo 'Switched to Mac 3'"
alias kbstat="curl -s http://$BRIDGE_IP/status"
```

### 2. Raycast / Alfred Script Commands

Create a simple Bash script and assign global shortcuts such as `Ctrl + 1`, `Ctrl + 2`, and `Ctrl + 3`:

```bash
#!/bin/bash

# Required parameters:
# @raycast.schemaVersion 1
# @raycast.title Switch Keyboard to Slot 0
# @raycast.mode compact

curl -s -X POST http://192.168.1.123/slots/activate -d '{"slot":0}'
echo "Switched to Slot 0"
```

### 3. macOS Shortcuts

Create a shortcut and add a **Get Contents of URL** action:

- URL: `http://192.168.1.123/slots/activate`
- Method: `POST`
- Request body (JSON): `{"slot": 1}`
- Pin it to the macOS menu bar or bind it to a Touch Bar button or keyboard shortcut.

---

## 🧪 Unit Tests

The project includes a complete local unit-test suite under `tests/`:

- `keyboard_report_test` verifies 8/9-byte to 11-byte report conversion, F1–F12 top-row mapping, Fn/Globe state, battery decoding, and LED decoding.
- `target_store_test` verifies NVS slot CRUD operations, snapshots, and active-slot logic.
- `ble_hid_test`, `bt_conn_test`, `bt_scan_test`, and `http_server_test` verify the Bluetooth state machines and HTTP API parsing with local mocks.

Run the tests directly from a host terminal:

```bash
cd tests
make test
```

---

## ❓ Troubleshooting (FAQ)

### Q1: Why can't the bridge find my Magic Keyboard?

- Make sure the Magic Keyboard is not actively connected to another Mac or iPad. Try turning it off and on again to put it into discoverable pairing mode.
- After calling `POST /scan/start`, wait three to five seconds before calling `GET /devices`.

### Q2: Why can't I use an ESP32-S3 or ESP32-C3?

- The Apple Magic Keyboard uses **Classic Bluetooth (BR/EDR)** rather than BLE advertising for its native connection. The ESP32-S3, C3, C6, and similar chips support only BLE in hardware and cannot operate as a Classic Bluetooth host. You must use the original ESP32.

### Q3: Why does the target Mac take one or two seconds to respond after switching slots?

- When changing slots, the ESP32 updates its BLE advertising identity and disconnects the previous host. The target Mac must discover the advertisement, reconnect, and complete security authentication. One to two seconds is a normal BLE reconnection delay.

### Q4: Why can't I reach the HTTP API after changing Wi-Fi networks?

- Run `idf.py menuconfig` again, update the SSID and password under `WiFi Control`, then rebuild and flash. You can also check the serial output for the newly assigned IP address.

### Q5: How can I inspect the cause and logs when the keyboard occasionally disconnects on macOS?

- **Method 1 (easiest): Check the bridge's web status endpoint.**
  - Open `http://<board-ip>/status` in a browser on the Mac. The returned JSON includes the most recent disconnect reason:

    ```json
    {
      "ble_connected": true,
      "last_disconnect_reason": "0x08 (Connection Timeout)"
    }
    ```

- **Method 2: Inspect low-level macOS Bluetooth logs in Terminal.**
  - Run the following command to inspect Bluetooth disconnect events and reason codes from the past day:

    ```bash
    # Show Bluetooth disconnect logs and reason codes from the past day
    log show --predicate 'process == "bluetoothd" AND eventMessage contains "reason"' --last 1d --info
    ```

- **Common error codes:**
  - `0x08 (Connection Timeout)`: Link supervision timeout, usually caused by 2.4 GHz packet loss or burst Wi-Fi interference. This project uses Apple's recommended six-second timeout and enables Wi-Fi Modem Sleep by default to mitigate the issue.
  - `0x13 (Remote User Terminated)`: The Mac actively disconnected, for example because it locked, slept, or Bluetooth was turned off manually. This is normal power-saving behavior.
  - `0x16 (Local Host Terminated)`: The ESP32 actively disconnected, for example because the active slot was changed in the console.
  - `0x22 (LMP Response Timeout)`: A link-layer control response timed out. When the ESP32 runs Classic Bluetooth (keyboard), BLE (Mac), and Wi-Fi STA simultaneously, an overly tight BLE connection interval can monopolize radio time and cause the Mac to disconnect while waiting for a response. The project mitigates this by relaxing the BLE connection interval to 15–30 ms with latency 2, reducing radio duty cycle.

---

## 📄 License

This project is licensed under the [Apache License 2.0](LICENSE).
