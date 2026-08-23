/*
 * keyboard_report.c - Apple Magic Keyboard A3203 HID 报告转换模块的实现
 *
 * 本模块不依赖 ESP-IDF，仅使用标准 C 库，保持纯函数特性，方便在主机上用
 * 本地 GCC/Clang 直接编译执行单元测试（tests/）。
 * 上游蓝牙回调只负责按 Report ID 1 筛选报告，本文件只处理 payload 转换。
 */

#include <string.h>

#include "keyboard_report.h"

/** 6 键无冲数组在上游输入报告中的起始偏移量（字节索引 2） */
#define A3203_KEY_ARRAY_OFFSET 2
/** 6 键无冲数组的最大长度（支持最多 6 个按键同时按下） */
#define A3203_KEY_ARRAY_LEN 6
/** Fn/Globe 标志位所在字节的偏移量（Report 模式下的字节索引 8） */
#define A3203_FN_BYTE_OFFSET 8
/** Fn/Globe 处于按下状态时的位掩码（Byte 8 bit 1, 即 0x02） */
#define A3203_FN_BIT 0x02

/** HID Keyboard Page 中 F1 键的 Usage 值 (0x3A) */
#define HID_KEYBOARD_F1 0x3A
/** 下游报告中顶排功能第 0 字节的偏移（字节索引 9） */
#define BRIDGE_TOP_ROW_BYTE_0_OFFSET 9
/** 下游报告中顶排功能第 1 字节的偏移（字节索引 10） */
#define BRIDGE_TOP_ROW_BYTE_1_OFFSET 10

/**
 * @brief 顶排 F1~F12 物理键码与下游 macOS 功能位的映射结构体
 */
typedef struct {
    uint8_t keyboard_usage;     /**< 上游上报的标准键盘键码 (F1=0x3A ... F12=0x45) */
    uint8_t downstream_offset;  /**< 转换后在下游 11 字节报告中的字节偏移 (9 或 10) */
    uint8_t downstream_bit;     /**< 对应的功能标志位掩码 */
} top_row_mapping_t;

/*
 * A3203 键盘在物理上按下顶排快捷键时（未按 Fn）：
 * 上游硬件仍会上报标准的 F1~F12 usage（0x3A~0x45）。
 * 为了让 macOS 识别为原生多媒体功能（亮度、调度中心、聚焦、音量等），
 * 下游 BLE HID 描述符声明了对应的 Vendor/Consumer bit。
 * 这里采用查表法（Table-driven）驱动映射，使代码结构清晰、易于维护扩展。
 */
static const top_row_mapping_t s_top_row_mappings[] = {
    /* F1 -> 亮度减 (Brightness Down) */
    {HID_KEYBOARD_F1 + 0, BRIDGE_TOP_ROW_BYTE_0_OFFSET, BRIDGE_BRIGHTNESS_DOWN_BIT},
    /* F2 -> 亮度加 (Brightness Up) */
    {HID_KEYBOARD_F1 + 1, BRIDGE_TOP_ROW_BYTE_0_OFFSET, BRIDGE_BRIGHTNESS_UP_BIT},
    /* F3 -> 调度中心 (Mission Control / Show All Windows) */
    {HID_KEYBOARD_F1 + 2, BRIDGE_TOP_ROW_BYTE_0_OFFSET, BRIDGE_MISSION_CONTROL_BIT},
    /* F4 -> 聚焦搜索 (Spotlight / Search) */
    {HID_KEYBOARD_F1 + 3, BRIDGE_TOP_ROW_BYTE_0_OFFSET, BRIDGE_SPOTLIGHT_BIT},
    /* F5 -> 听写与 Siri (Dictation / Voice Command) */
    {HID_KEYBOARD_F1 + 4, BRIDGE_TOP_ROW_BYTE_0_OFFSET, BRIDGE_DICTATION_BIT},
    /* F6 -> 勿扰模式 (Do Not Disturb) */
    {HID_KEYBOARD_F1 + 5, BRIDGE_TOP_ROW_BYTE_0_OFFSET, BRIDGE_DO_NOT_DISTURB_BIT},
    /* F7 -> 上一曲 / 快退 (Rewind) */
    {HID_KEYBOARD_F1 + 6, BRIDGE_TOP_ROW_BYTE_0_OFFSET, BRIDGE_REWIND_BIT},
    /* F8 -> 播放 / 暂停 (Play/Pause) */
    {HID_KEYBOARD_F1 + 7, BRIDGE_TOP_ROW_BYTE_0_OFFSET, BRIDGE_PLAY_PAUSE_BIT},
    /* F9 -> 下一曲 / 快进 (Fast Forward) */
    {HID_KEYBOARD_F1 + 8, BRIDGE_TOP_ROW_BYTE_1_OFFSET, BRIDGE_FAST_FORWARD_BIT},
    /* F10 -> 静音 (Mute) */
    {HID_KEYBOARD_F1 + 9, BRIDGE_TOP_ROW_BYTE_1_OFFSET, BRIDGE_MUTE_BIT},
    /* F11 -> 音量减 (Volume Down) */
    {HID_KEYBOARD_F1 + 10, BRIDGE_TOP_ROW_BYTE_1_OFFSET, BRIDGE_VOLUME_DOWN_BIT},
    /* F12 -> 音量加 (Volume Up) */
    {HID_KEYBOARD_F1 + 11, BRIDGE_TOP_ROW_BYTE_1_OFFSET, BRIDGE_VOLUME_UP_BIT},
};

/**
 * @brief 尝试将一个标准 Usage 转换为顶排多媒体位
 * @param usage 待检查的键码
 * @param downstream 目标 11 字节报告指针（若匹配，将在对应字节置位）
 * @return true 该键码是顶排 F1~F12 且已转换；false 该键码不是顶排功能键
 */
static bool translate_top_row_usage(
    uint8_t usage,
    uint8_t downstream[BRIDGE_DOWNSTREAM_KEYBOARD_REPORT_LEN])
{
    for (size_t index = 0;
         index < sizeof(s_top_row_mappings) / sizeof(s_top_row_mappings[0]);
         ++index) {
        const top_row_mapping_t *mapping = &s_top_row_mappings[index];
        if (mapping->keyboard_usage == usage) {
            downstream[mapping->downstream_offset] |= mapping->downstream_bit;
            return true;
        }
    }
    return false;
}

bool keyboard_report_translate_a3203(
    const uint8_t *upstream, size_t upstream_len,
    uint8_t downstream[BRIDGE_DOWNSTREAM_KEYBOARD_REPORT_LEN])
{
    /* 参数有效性校验：必须是有效指针且长度为 8 (Boot) 或 9 (Report) 字节 */
    if (upstream == NULL || downstream == NULL ||
            (upstream_len != A3203_BOOT_KEYBOARD_REPORT_LEN &&
             upstream_len != A3203_REPORT_KEYBOARD_REPORT_LEN)) {
        if (downstream != NULL) {
            memset(downstream, 0, BRIDGE_DOWNSTREAM_KEYBOARD_REPORT_LEN);
        }
        return false;
    }

    /*
     * 步骤 1：初始化下游报告缓冲区，并将上游公共前缀复制到下游。
     * Boot 模式的 8 字节或 Report 模式的 9 字节均自动补零到 11 字节。
     */
    memset(downstream, 0, BRIDGE_DOWNSTREAM_KEYBOARD_REPORT_LEN);
    memcpy(downstream, upstream, upstream_len);

    /*
     * 步骤 2：判断是否需要执行顶排 F1~F12 到系统快捷键的转换。
     * - Boot 模式（8字节）：无法携带物理 Fn 状态，严格保持标准 Boot Keyboard 语义（透传 F1~F12）；
     * - Report 模式（9字节）且按住了 Fn/Globe 键（Byte 8 bit 1 为 1）：
     *   用户意图为触发标准 F1~F12 功能键，因此不进行顶排功能转换，直接透传，
     *   与原生键盘按住 Fn 时的行为完全一致。
     */
    if (upstream_len != A3203_REPORT_KEYBOARD_REPORT_LEN ||
            (upstream[A3203_FN_BYTE_OFFSET] & A3203_FN_BIT) != 0) {
        return true;
    }

    /*
     * 步骤 3：未按 Fn 时的顶排键转换与 6 键数组压紧（Array Compaction）。
     * 遍历 6 键数组：
     * - 如果某个键被成功转换为顶排多媒体位（如亮度、音量），则该键必须从 6 键数组中移除；
     * - 未被转换的普通按键（如字母、数字）顺序向前填入 output_index；
     * - 剩余空位必须全部填充 0，避免 6 键数组中间出现无效空洞或重复键码。
     */
    size_t output_index = A3203_KEY_ARRAY_OFFSET;
    for (size_t input_index = A3203_KEY_ARRAY_OFFSET;
         input_index < A3203_KEY_ARRAY_OFFSET + A3203_KEY_ARRAY_LEN;
         ++input_index) {
        uint8_t usage = upstream[input_index];
        if (!translate_top_row_usage(usage, downstream)) {
            downstream[output_index++] = usage;
        }
    }
    /* 数组末尾补零 */
    while (output_index < A3203_KEY_ARRAY_OFFSET + A3203_KEY_ARRAY_LEN) {
        downstream[output_index++] = 0;
    }

    return true;
}

bool keyboard_led_report_decode(uint8_t report_id, const uint8_t *data,
                                size_t length, uint8_t *keyboard_leds)
{
    if (data == NULL || keyboard_leds == NULL) {
        return false;
    }

    uint8_t value;
    /* 兼容两类主机 Output 事件载荷：纯 1 字节 LED 数据，或 2 字节（带有 Report ID 前缀） */
    if (length == 1) {
        value = data[0];
    } else if (length == 2 && data[0] == report_id) {
        value = data[1];
    } else {
        return false;
    }

    /*
     * 在 HID 描述符中，LED 报告的 Bits 5~7 属于 Constant 保留对齐位，
     * 使用掩码 0x1F 进行过滤，仅保留 5 颗标准 LED 状态。
     */
    *keyboard_leds = value & KEYBOARD_LED_VALID_MASK;
    return true;
}

bool a3203_battery_report_decode(const uint8_t *data, size_t length,
                                 uint8_t *battery_level,
                                 uint8_t *battery_flags)
{
    if (data == NULL || battery_level == NULL || battery_flags == NULL ||
            length != A3203_BATTERY_REPORT_LEN) {
        return false;
    }

    /*
     * Report ID 0x90 布局：
     * Byte 0: 电池状态标志位 (Bit 0: Good, Bit 1: Charging, Bit 2: Fully Charged)
     * Byte 1: 剩余电量百分比 Remaining Capacity (0~100)
     * 这里对异常溢出数值进行安全限幅 (Max 100)。
     */
    *battery_flags = data[0] & A3203_BATTERY_FLAGS_VALID_MASK;
    *battery_level = data[1] > 100 ? 100 : data[1];
    return true;
}
