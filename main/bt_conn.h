/* Modified 2026-12-17 for dual-input connections and synchronized BOOT switching. */
#pragma once

/*
 * bt_conn.h - 经典蓝牙设备连接模块（公共接口）
 *
 * 这个模块负责"真正建立经典蓝牙（BR/EDR）连接"：
 *   - 使用 ESP-IDF 自带的 Classic HID Host（esp_hidh）连接 Magic Keyboard
 *     这类 HID 键盘，底层会自动完成 SDP 查询和 HID 控制/中断通道建立。
 *   - 连接过程中处理配对：老式设备用固定 PIN "0000"，新式设备走
 *     SSP（只对目标设备自动确认），全程无需人工干预。
 *   - 键盘上报的按键数据通过 esp_hidh 的输入事件收进来打日志
 *     （这是后面做"键值转发"的数据来源）。
 *
 * 用法：在 bt_scan_init() 之后调用 bt_conn_init()；
 * 另外 bt_scan 的 GAP 回调收到配对相关事件时，要转发给
 * bt_conn_gap_event() 处理（见 bt_scan.c 里的 bt_gap_cb）。
 */

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_gap_bt_api.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 连接状态 */
typedef enum {
    BT_CONN_STATE_IDLE = 0,        /* 空闲：还没尝试连接 */
    BT_CONN_STATE_CONNECTING,      /* 正在连接/配对中 */
    BT_CONN_STATE_CONNECTED,       /* 已建立 L2CAP 连接 */
    BT_CONN_STATE_DISCONNECTED,    /* 已断开（可能是主动断开，也可能对方断开） */
} bt_conn_state_t;

/* 一次查询返回的连接状态快照 */
typedef struct {
    bt_conn_state_t state;      /* 当前状态 */
    char bda[18];               /* 正在连接 / 已连接的设备蓝牙地址 */
    char name[249];             /* 已连接设备的可读名字（查不到则为空串） */
    bool is_trackpad;
    uint32_t pointer_rx;
    uint32_t pointer_tx;
    uint32_t pointer_moves;
    uint32_t pointer_clicks;
    uint32_t keyboard_rx;
    uint8_t transport;
} bt_conn_status_t;

/*
 * 初始化连接模块。
 * 必须在 bt_scan_init() 之后调用（需要蓝牙协议栈已就绪）。
 * 返回 ESP_OK 表示成功。
 */
esp_err_t bt_conn_init(void);

/*
 * 发起连接。参数 bda 是目标设备的蓝牙地址字符串，格式 "aa:bb:cc:dd:ee:ff"。
 * 会先停止扫描，再把 ESP32 设为可连接，然后向该设备的 HID 中断通道发起 L2CAP 连接。
 * 返回 ESP_OK 表示"连接动作已发出"，连接是否成功要看后续状态（GET /status）。
 */
esp_err_t bt_conn_connect(const char *bda);
esp_err_t bt_conn_connect_ble(const char *bda, uint8_t addr_type);
#ifdef ESP_PLATFORM
#include "esp_gap_ble_api.h"
bool bt_conn_handle_ble_gap_event(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param);
esp_err_t bt_conn_describe(void);
#endif

/*
 * 断开当前连接（如果没有连接则无操作）。
 */
esp_err_t bt_conn_disconnect(void);

/*
 * 取当前连接状态快照，供 HTTP 接口查询。
 */
esp_err_t bt_conn_get_status(bt_conn_status_t *status);

/*
 * 转发 GAP 配对相关事件（PIN 请求 / SSP 确认 / 认证完成等）。
 * 由 bt_scan 的 GAP 回调在收到这些事件时调用，本函数负责自动应答。
 */
void bt_conn_gap_event(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param);

/*
 * 把 Mac 下发的键盘 LED 状态（如 Caps Lock 亮灭）写回上游 Magic Keyboard
 * （通过 Classic HID 中断通道发送 Output Report，内部有队列 + 独立任务，
 * 双写防丢，可在蓝牙事件回调里安全调用）。
 */
esp_err_t bt_conn_keyboard_led_update(uint8_t keyboard_leds);

/* Suppress an already-held button on the new Mac until it is released. */
void bt_conn_pointer_switch_prepare(void);

#ifdef __cplusplus
}
#endif
