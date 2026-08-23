#pragma once

/*
 * keyboard_report.h - Apple Magic Keyboard A3203 HID 报告转换模块（纯 C，不依赖 ESP-IDF）
 *
 * 【模块定位】
 * 本模块是纯逻辑层，独立于硬件和蓝牙协议栈，方便在主机上用本地 GCC/Clang 直接编译做单元测试。
 * 核心任务：把 Apple Magic Keyboard A3203 的原生 HID 上报数据
 *   （9 字节 Report 模式，或 8 字节 Boot 模式）转换为下游标准的 11 字节扩展键盘报告。
 *
 * 【下游 11 字节 Payload 结构】
 * - [0]       Modifiers: 修饰键掩码 (Left/Right Ctrl, Shift, Alt/Opt, GUI/Cmd)
 * - [1]       Apple Reserved: 原样保留 Apple 原厂保留字节
 * - [2..7]    6-Key Array: 6 键无冲键码数组 (Usage Page 0x07)
 * - [8]       Apple Vendor Bits: bit 1 为 Fn/Globe 地球键 (Page 0xFF01 Usage 0x03)
 * - [9..10]   macOS 顶排功能位：未按 Fn 时，物理 F1~F12 映射出的系统与多媒体功能
 *
 * 【顶排 F1~F12 与 Fn/Globe 特殊处理（保证与原生键盘一致）】
 * - 未按 Fn/Globe：物理 F1~F12 从 6 键数组剔除，转换为 Byte 9/10 的 macOS 系统/多媒体位
 *   （亮度、调度中心、聚焦、听写/Siri、勿扰、媒体控制、音量、静音等）；
 * - 按住 Fn/Globe：F1~F12 保持标准 HID 键码 (0x3A~0x45) 直接透传，与原生键盘一致；
 * - Fn/Globe 键本身在 Byte 8 bit 1 置位，让 macOS 识别 SupportsGlobeKey=Yes 并启用输入法切换。
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** 标准 HID Boot Protocol 键盘报告长度 (8 字节) */
#define A3203_BOOT_KEYBOARD_REPORT_LEN 8

/** A3203 在 Report Protocol 下的原生键盘输入报告长度 (9 字节，末尾多出 Apple 私有位) */
#define A3203_REPORT_KEYBOARD_REPORT_LEN 9

/** 转换后下游扩展键盘输入报告长度 (11 字节) */
#define BRIDGE_DOWNSTREAM_KEYBOARD_REPORT_LEN 11

/*
 * ============================================================================
 * 下游扩展报告 Byte 9: Apple 厂商专有亮度与 macOS 系统功能位定义
 * ============================================================================
 */
/** 屏幕亮度 + (Usage Page 0xFF01, Usage 0x20) */
#define BRIDGE_BRIGHTNESS_UP_BIT 0x01
/** 屏幕亮度 - (Usage Page 0xFF01, Usage 0x21) */
#define BRIDGE_BRIGHTNESS_DOWN_BIT 0x02
/** 调度中心 / Mission Control (Consumer Page 0x0C, Usage 0x029F) */
#define BRIDGE_MISSION_CONTROL_BIT 0x04
/** 聚焦搜索 / Spotlight (Consumer Page 0x0C, Usage 0x0221) */
#define BRIDGE_SPOTLIGHT_BIT 0x08
/** 听写与 Siri / Dictation (Consumer Page 0x0C, Usage 0x00CF) */
#define BRIDGE_DICTATION_BIT 0x10
/** 勿扰模式 / Do Not Disturb (Generic Desktop Page 0x01, Usage 0x009B) */
#define BRIDGE_DO_NOT_DISTURB_BIT 0x20
/** 媒体上一曲 / 快退 (Consumer Page 0x0C, Usage 0x00B4) */
#define BRIDGE_REWIND_BIT 0x40
/** 媒体播放/暂停 (Consumer Page 0x0C, Usage 0x00CD) */
#define BRIDGE_PLAY_PAUSE_BIT 0x80

/*
 * ============================================================================
 * 下游扩展报告 Byte 10: Consumer Page 媒体控制与音量位定义
 * ============================================================================
 */
/** 媒体下一曲 / 快进 (Consumer Page 0x0C, Usage 0x00B3) */
#define BRIDGE_FAST_FORWARD_BIT 0x01
/** 静音开关 (Consumer Page 0x0C, Usage 0x00E2) */
#define BRIDGE_MUTE_BIT 0x02
/** 音量 - (Consumer Page 0x0C, Usage 0x00EA) */
#define BRIDGE_VOLUME_DOWN_BIT 0x04
/** 音量 + (Consumer Page 0x0C, Usage 0x00E9) */
#define BRIDGE_VOLUME_UP_BIT 0x08

/** 标准 HID 键盘 LED 指示灯有效掩码 (5 种 LED: NumLock, CapsLock, ScrollLock, Compose, Kana) */
#define KEYBOARD_LED_VALID_MASK 0x1F

/*
 * ============================================================================
 * A3203 电池电量报告 (Report ID 0x90) 相关定义
 * ============================================================================
 */
/** 电量报告载荷长度 (2 字节: Byte 0=状态标志, Byte 1=电量百分比 0~100) */
#define A3203_BATTERY_REPORT_LEN 2
/** 电池状态正常位 (Good Battery) */
#define A3203_BATTERY_GOOD_BIT 0x01
/** 电池充电中标志位 (Charging) */
#define A3203_BATTERY_CHARGING_BIT 0x02
/** 电池已充满标志位 (Fully Charged) */
#define A3203_BATTERY_FULLY_CHARGED_BIT 0x04
/** 电池状态有效位掩码 (前 3 位有效) */
#define A3203_BATTERY_FLAGS_VALID_MASK 0x07

/*
 * 把 A3203 上游键盘输入报告转换并重构为下游 11 字节报告。
 *
 * 转换规则：
 *   1. 若输入为 8 字节 Boot 协议报告：原样填充前 8 字节，后 3 字节置 0（保持 BIOS/Boot 兼容）；
 *   2. 若输入为 9 字节 Report 协议报告：
 *      - 检测到 Fn/Globe 按下（Byte 8 bit 1 置位）：透传物理按键（F1~F12 保持标准
 *        Usage 0x3A~0x45），不触发顶排功能转换，与原生键盘一致；
 *      - 未按住 Fn/Globe：检查 6 键数组中的 F1~F12 键码，将其剔除并转换为 Byte 9/10
 *        的 macOS 系统/多媒体位，同时对剩余普通键做数组压紧（Compaction）。
 *
 * 返回 true 转换成功；false 参数不合法或长度不支持。
 */
bool keyboard_report_translate_a3203(
    const uint8_t *upstream, size_t upstream_len,
    uint8_t downstream[BRIDGE_DOWNSTREAM_KEYBOARD_REPORT_LEN]);

/*
 * 解析下游主机发来的键盘 LED Output 报告（如 Caps Lock 状态）。
 * 兼容两种格式：纯 1 字节 LED 掩码载荷，或 2 字节（带 Report ID 前缀）。
 * 返回 true 解析成功；false 格式不匹配或空指针。
 */
bool keyboard_led_report_decode(uint8_t report_id, const uint8_t *data,
                                size_t length, uint8_t *keyboard_leds);

/*
 * 解析 A3203 的电池电量报告 (Report ID 0x90)。
 * data 为 2 字节：Byte 0=状态标志位，Byte 1=剩余电量百分比 (0~100，溢出限幅到 100)。
 * 返回 true 解析成功；false 长度不符或指针为空。
 */
bool a3203_battery_report_decode(const uint8_t *data, size_t length,
                                 uint8_t *battery_level,
                                 uint8_t *battery_flags);

#ifdef __cplusplus
}
#endif
