/* Modified 2026-12-17 for dual-input connections and synchronized BOOT switching. */
#pragma once

/*
 * ble_hid.h - BLE HID 键盘外设模块（公共接口）
 *
 * 这个模块让 ESP32 对外扮演一把 BLE HID 键盘（桥接下游出口）。
 * 实现基于 ESP-IDF 自带的 esp_hidd（HID Device 组件）：
 *   - 用 Apple Magic Keyboard A3203 的 11 字节扩展键盘报告描述符；
 *   - 注入 Apple PnP ID（VID 0x004c / PID 0x0320），并把 PnP 来源从
 *     USB(0x02) 改写为 Bluetooth SIG(0x01)，让 macOS 走 Apple 键盘处理路径；
 *   - 广播广告里带 128 位形式的 HID 服务 UUID（标准 0x1812 的 128 位扩展），
 *     macOS 才能识别为 BLE HID 键盘；设备名放 scan response。
 *
 * 经典蓝牙那边（bt_conn）连上 Magic Keyboard 后，把翻译好的 11 字节报告
 * 通过 ble_hid_keyboard_report() 转过来，这里用 esp_hidd 的 GATT Notify 发出去。
 *
 * 用法：在 bt_scan_init()（已启用 Bluedroid）之后调用 ble_hid_init()。
 * 与经典蓝牙模式（扫描/连接 Magic Keyboard）同时工作，互不干扰。
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 下游扩展键盘输入报告长度（与 keyboard_report.h 的 11 字节报告一致） */
#define BLE_HID_KEYBOARD_REPORT_LEN 11

/*
 * 初始化 BLE HID 键盘外设。
 * 必须在 bt_scan_init() 之后调用（需要 Bluedroid 已启用）。
 * 注册 GAP/GATTS 回调、设置安全参数、初始化 esp_hidd、配置广播并开始广播。
 * 返回 ESP_OK 表示成功。
 */
esp_err_t ble_hid_init(void);

/*
 * 把一帧键盘按键报告（11 字节扩展报告，即 keyboard_report_translate_a3203()
 * 的输出）转发给当前已连接并启用 Notify 的 Mac。
 * 没有连接 / 未认证时静默丢弃（键盘是时延敏感流，不阻塞）。
 * data 必须指向 BLE_HID_KEYBOARD_REPORT_LEN 字节。
 */
void ble_hid_keyboard_report(const uint8_t report[BLE_HID_KEYBOARD_REPORT_LEN]);

/* Seven-byte relative mouse report: five buttons, signed 16-bit X/Y, wheel/pan.
 * Returns true when queued for transfer; completion is asynchronous.
 * Returns false while disconnected, unauthenticated, awaiting HID setup or switching slots. */
bool ble_hid_pointer_report(const uint8_t report[7]);

/*
 * 设置"活动目标"连接策略。
 * bda 为 BLE 地址字符串（"aa:bb:cc:dd:ee:ff"），只有该 Mac 允许连接/配对；
 * 传 NULL 或空串表示不限制（任意 Mac 都能连，用于初次配对/调试）。
 * 如果当前已连接的是其它 Mac，会主动断开，让新目标可以连上来。
 */
esp_err_t ble_hid_set_active_peer(const char *bda);

/*
 * 取当前已连接的 Mac 的 BLE 地址（空串表示未连接）。
 * 供 HTTP 状态查询使用。
 */
void ble_hid_get_connected_peer(char *bda_out, size_t len);

/* 是否已有 Mac 连接（供 HTTP 状态查询） */
bool ble_hid_is_connected(void);

/*
 * 取最近一次 Mac BLE 断开的原因（供 HTTP 状态与排查使用）。
 * reason_code: 底层 HCI/GATT 断开错误码（如 0x08 超时、0x13 远端用户主动断开）
 * reason_str_out: 格式化可读描述字符串（如 "0x08 (Connection Timeout)"，未断开过为 "none"）
 */
void ble_hid_get_disconnect_info(uint16_t *reason_code, char *reason_str_out,
                                 size_t max_len);

/*
 * 清除并重置 Mac BLE 最近一次断开原因记录（恢复为 "none"）。
 */
void ble_hid_reset_disconnect_info(void);

/* 主动断开当前已连接的 Mac（空出唯一连接槽位），保持广播继续 */
esp_err_t ble_hid_disconnect(void);

/*
 * 切换到指定槽位（0..2）：断开当前连接，并把本机 BLE 身份换成该槽位的地址
 * （槽 0 公共地址，槽 1/2 独立静态随机地址），实现三槽物理隔离、杜绝抢连。
 * 配合 ble_hid_set_active_peer() 一起用。
 */
esp_err_t ble_hid_switch_slot(uint8_t slot);

/* 对端 Mac 连接/配对事件回调类型（在蓝牙事件任务里执行，勿做耗时操作） */
typedef void (*ble_hid_peer_callback_t)(const char *bda, bool authenticated);

/* 注册对端事件回调：Mac 完成配对认证成功时回调 (bda, true) */
esp_err_t ble_hid_peer_callback_set(ble_hid_peer_callback_t callback);

/*
 * 把上游 Magic Keyboard 的真实电量（A3203 报告 ID 0x90 解析结果）写入
 * BLE 标准 Battery Service (0x180F)，让 Mac 显示真实电量。
 * level 为 0~100 百分比；flags 为电池状态位（预留，暂未透传给 BLE）。
 * 内部用队列 + 独立任务异步写入，可在蓝牙事件回调里安全调用。
 */
esp_err_t ble_hid_battery_update(uint8_t level, uint8_t flags);

/* 取当前已写入 Battery Service 的电量（供 HTTP 状态查询），无有效值时返回 false */
bool ble_hid_get_battery(uint8_t *level_out, uint8_t *flags_out);

/* Mac 下发键盘 LED Output 报告（如 Caps Lock 亮灭）变化回调类型。
 * 在蓝牙事件任务里执行，勿做耗时操作；只应把状态转给上游键盘写回。 */
typedef void (*ble_hid_keyboard_led_callback_t)(uint8_t keyboard_leds,
                                                void *context);

/* 注册键盘 LED 变化回调：Mac 下发新的 Caps Lock 状态时回调 keyboard_leds（bit 1 为 Caps Lock） */
esp_err_t ble_hid_keyboard_led_callback_set(ble_hid_keyboard_led_callback_t callback,
                                            void *context);

/* 取 Mac 最近一次下发的键盘 LED 掩码（供上游重连后同步），未收到过则返回 0 */
void ble_hid_get_keyboard_leds(uint8_t *leds_out);

#ifdef __cplusplus
}
#endif

void ble_hid_log_status(void);
