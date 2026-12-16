# ESP32 Keyboard + Trackpad Switch

BLE mouse replacement: [Lofree keyboard + MAUS mouse setup](docs/keyboard-mouse.zh-CN.md).

[简体中文](README.zh-CN.md)

Use one Lofree BLE keyboard and one Apple Magic Trackpad 2 with two Macs. Both
input devices remain connected to the ESP32; a short press of the board's BOOT
button switches their shared destination between Mac A and Mac B.

This modified version is based on [Magic Keyboard Bridge ESP32](https://github.com/shawnuan/magic-keyboard-bridge-esp32),
upstream commit `50def3247d6863979f0559a404166005f79c83c2`. See [NOTICE](NOTICE)
and [LICENSE](LICENSE) for attribution and the Apache-2.0 license.

## Tested hardware and behavior

- Original ESP32, specifically ESP32-D0WD-V3 revision 3.1 with 4 MB flash.
- Lofree `DOT 2@Lofree` keyboard over BLE, with standard eight-byte keyboard input.
- Apple Magic Trackpad 2 (`004c:0265`) over Classic Bluetooth, using basic relative movement and physical clicks.
- Two macOS hosts, with a separate persistent BLE identity for each target slot.
- ESP-IDF **v5.4.2**.

Both Macs were tested with keyboard input and trackpad movement/clicks, including
repeated BOOT round trips. The upstream keyboard and trackpad connections stayed
online while the selected Mac disconnected and the other Mac reconnected.
Switching is reconnect-based; the Macs are not kept connected simultaneously.

```mermaid
flowchart LR
    K["Lofree keyboard · BLE"] --> E["ESP32 input bridge"]
    T["Magic Trackpad · Classic BT"] --> E
    B["BOOT · GPIO0"] --> E
    E --> A["Selected Mac: keyboard + mouse"]
```

## Build and flash

Activate an ESP-IDF v5.4.2 environment, then run from this checkout:

```sh
idf.py set-target esp32
idf.py build
idf.py -p /dev/cu.usbmodemXXXX flash
```

Use your actual serial port (`/dev/ttyUSB0` is common on Linux).
`sdkconfig.defaults` is tracked; generated `sdkconfig` and build output are ignored.
Wi-Fi and the upstream project's HTTP server are not started in this variant.
The original ESP32 is required for Classic Bluetooth; ESP32-S3/C3 are not drop-in replacements.

A hardware-tested merged image is included in [firmware](firmware/). Check its
SHA-256 checksum before use. Flashing the merged image at `0x0` is a fresh install
and requires configuring and pairing the devices again. Updating only the app
partition, as `idf.py flash` does for this project, preserves NVS pairing data.
The prebuilt image is the tested firmware snapshot; a fresh build can have
different version metadata and a different binary checksum.

## First-time setup

1. Power the ESP32 by USB and keep both input devices awake. Disconnect the
   original keyboard/trackpad from direct Mac connections during setup.
2. Open the 115200-baud USB serial console. An optional Python helper is provided:

   ```sh
   python3 -m venv .venv
   .venv/bin/python -m pip install -r tools/requirements.txt
   .venv/bin/python tools/bridge_control.py --port /dev/cu.usbmodemXXXX
   ```

3. Put the Lofree channel into pairing mode. Run `ble-scan`; note its address
   and address type, then run `connect-ble <keyboard-address> <address-type>`.
4. Run `trackpad-connect <trackpad-address>` to enable the independent Classic
   trackpad link. This does not replace or disconnect the keyboard link.
5. Run `slot 0`; on Mac A, pair **ESP32-Input-Bridge-1** in Bluetooth settings.
6. Short-press BOOT, or run `slot 1`; on Mac B, pair **ESP32-Input-Bridge-2**.
7. Test typing, trackpad movement and physical clicks on both Macs.

Addresses and pairing keys are stored on the board in NVS, not in this repository.
Both upstream devices reconnect independently after a restart; a sleeping device
may need to be woken before reconnecting.

## Daily use

Short-press and release **BOOT** (under one second) to switch both inputs together.
Wait for the selected Mac to reconnect before typing or moving the pointer.
EN/RST/RESET restarts the board. USB provides power and configuration; it is not
used as a USB keyboard or mouse connection.

The bridge releases keys/buttons on the old Mac before switching. Keys or buttons
held across a switch are suppressed until released. Keyboard, pointer and release
reports share a serialized BLE transmit path.

## Serial commands

| Command | Purpose |
| --- | --- |
| `status` | Selected Mac, keyboard state/report count, independent trackpad state/counters |
| `ble-scan` | Scan BLE devices for 15 seconds |
| `connect-ble <address> <type>` | Configure/connect the primary BLE keyboard |
| `trackpad-connect <address>` | Persist/enable the independent Classic trackpad link |
| `slot 0` / `slot 1` | Switch both input streams to Mac A / B |
| `describe` | Print the primary keyboard's HID report metadata |
| `scan` / `devices` / `stop` | Classic Bluetooth discovery tools |
| `connect <address>` | Legacy single-primary Classic connection; not needed for daily dual-device use |
| `disconnect` | Disconnect the primary keyboard; the independent trackpad link is retained |

`TRACKPAD connections` counts upstream trackpad connections. It should not increase
when only the target Mac changes. Input is intentionally paused during switching;
a difference between received and transmitted counters is not necessarily a radio error.
Some USB serial adapters reset the board when the console is opened.

## Tests

Host tests use the supplied ESP-IDF mocks and require a C compiler and Make:

```sh
make -C tests test
```

Ten suites passed on macOS/Clang. They cover independent device routing and NVS
storage, reconnect isolation, pointer decoding, held-key/button suppression,
release-before-switch behavior and authentication-event ordering, in addition to
upstream regression tests. The combined HID descriptor was also checked using
the ESP-IDF parser, and the firmware was tested on the hardware listed above.

## Current scope

- Basic trackpad movement and physical clicking; no multitouch scrolling, zoom,
  system gestures or synthesized tap-to-click.
- Ordinary keyboard input is tested; 15-byte NKRO reports, media-key forwarding
  and BLE keyboard Caps Lock LED synchronization are outside this version's scope.
- The independent trackpad decoder targets the tested Magic Trackpad 2 model.
- Device discovery, configuration and Mac pairing are manual; there is no Wi-Fi UI.

Historical upstream documentation is retained under [docs/upstream](docs/upstream/).
It describes the original keyboard-only HTTP-controlled project rather than this
variant's runtime behavior.

Modified on 2026-12-17 for simultaneous keyboard/trackpad connections and synchronized BOOT switching.
