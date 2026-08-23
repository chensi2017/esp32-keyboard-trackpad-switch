/*
 * keyboard_report_test.c - keyboard_report 模块主机侧完整单元测试
 */

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "keyboard_report.h"

static void assert_report(const uint8_t *actual, const uint8_t *expected)
{
    assert(memcmp(actual, expected, BRIDGE_DOWNSTREAM_KEYBOARD_REPORT_LEN) == 0);
}

int main(void)
{
    printf("Running keyboard_report_test...\n");

    uint8_t output[BRIDGE_DOWNSTREAM_KEYBOARD_REPORT_LEN];

    /* =========================================================================
     * 1. 顶排 F1~F12 独立转换与 Fn 保持透传（全键逐一覆盖）
     * ========================================================================= */
    const struct {
        uint8_t usage;
        uint8_t byte_9;
        uint8_t byte_10;
        const char *name;
    } top_row_cases[] = {
        {0x3A, BRIDGE_BRIGHTNESS_DOWN_BIT, 0, "F1 (Brightness Down)"},
        {0x3B, BRIDGE_BRIGHTNESS_UP_BIT, 0, "F2 (Brightness Up)"},
        {0x3C, BRIDGE_MISSION_CONTROL_BIT, 0, "F3 (Mission Control)"},
        {0x3D, BRIDGE_SPOTLIGHT_BIT, 0, "F4 (Spotlight)"},
        {0x3E, BRIDGE_DICTATION_BIT, 0, "F5 (Dictation)"},
        {0x3F, BRIDGE_DO_NOT_DISTURB_BIT, 0, "F6 (Do Not Disturb)"},
        {0x40, BRIDGE_REWIND_BIT, 0, "F7 (Rewind)"},
        {0x41, BRIDGE_PLAY_PAUSE_BIT, 0, "F8 (Play/Pause)"},
        {0x42, 0, BRIDGE_FAST_FORWARD_BIT, "F9 (Fast Forward)"},
        {0x43, 0, BRIDGE_MUTE_BIT, "F10 (Mute)"},
        {0x44, 0, BRIDGE_VOLUME_DOWN_BIT, "F11 (Volume Down)"},
        {0x45, 0, BRIDGE_VOLUME_UP_BIT, "F12 (Volume Up)"},
    };

    for (size_t i = 0; i < sizeof(top_row_cases) / sizeof(top_row_cases[0]); ++i) {
        /* 未按 Fn：键码从 6 键数组剔除，置位 Byte 9/10 */
        uint8_t input[A3203_REPORT_KEYBOARD_REPORT_LEN] = {0};
        input[2] = top_row_cases[i].usage;
        assert(keyboard_report_translate_a3203(input, sizeof(input), output));
        assert(output[2] == 0);
        assert(output[9] == top_row_cases[i].byte_9);
        assert(output[10] == top_row_cases[i].byte_10);

        /* 按住 Fn (Byte 8 bit 1 = 0x02)：标准 F1~F12 键码透传，Byte 9/10 保持 0 */
        input[8] = 0x02;
        assert(keyboard_report_translate_a3203(input, sizeof(input), output));
        assert(output[2] == top_row_cases[i].usage);
        assert(output[8] == 0x02);
        assert(output[9] == 0);
        assert(output[10] == 0);
    }

    /* =========================================================================
     * 2. 6 键数组压紧（Array Compaction）全排列与边缘位置测试
     * ========================================================================= */
    /* 2.1 单个 F1 出现在 6 键数组的 0..5 每一个位置，其余 5 个普通键向前压紧 */
    for (size_t pos = 0; pos < 6; pos++) {
        uint8_t input[A3203_REPORT_KEYBOARD_REPORT_LEN] = {0};
        uint8_t key_val = 0x04; /* Key 'A' */
        for (size_t k = 0; k < 6; k++) {
            if (k == pos) {
                input[2 + k] = 0x3A; /* F1 */
            } else {
                input[2 + k] = key_val++;
            }
        }
        assert(keyboard_report_translate_a3203(input, sizeof(input), output));
        /* 转换后：5 个普通键紧凑排列在 output[2..6]，output[7] 为 0 */
        assert(output[2] == 0x04);
        assert(output[3] == 0x05);
        assert(output[4] == 0x06);
        assert(output[5] == 0x07);
        assert(output[6] == 0x08);
        assert(output[7] == 0);
        assert(output[9] == BRIDGE_BRIGHTNESS_DOWN_BIT);
        assert(output[10] == 0);
    }

    /* 2.2 间隔交替：普通键与功能键交替出现 [A, F1, B, F2, C, F3] */
    const uint8_t interleaved_in[] = {0, 0, 0x04, 0x3A, 0x05, 0x3B, 0x06, 0x3C, 0};
    const uint8_t interleaved_expected[] = {
        0, 0, 0x04, 0x05, 0x06, 0, 0, 0, 0,
        BRIDGE_BRIGHTNESS_DOWN_BIT | BRIDGE_BRIGHTNESS_UP_BIT | BRIDGE_MISSION_CONTROL_BIT, 0
    };
    assert(keyboard_report_translate_a3203(interleaved_in, sizeof(interleaved_in), output));
    assert_report(output, interleaved_expected);

    /* 2.3 全部 6 键均为顶排功能键 [F1, F2, F3, F4, F5, F6] */
    const uint8_t all_top_1_in[] = {0, 0, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0};
    const uint8_t all_top_1_expected[] = {
        0, 0, 0, 0, 0, 0, 0, 0, 0,
        BRIDGE_BRIGHTNESS_DOWN_BIT | BRIDGE_BRIGHTNESS_UP_BIT |
        BRIDGE_MISSION_CONTROL_BIT | BRIDGE_SPOTLIGHT_BIT |
        BRIDGE_DICTATION_BIT | BRIDGE_DO_NOT_DISTURB_BIT, 0
    };
    assert(keyboard_report_translate_a3203(all_top_1_in, sizeof(all_top_1_in), output));
    assert_report(output, all_top_1_expected);

    /* 2.4 全部 6 键均为顶排后半段 [F7, F8, F9, F10, F11, F12] */
    const uint8_t all_top_2_in[] = {0, 0, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0};
    const uint8_t all_top_2_expected[] = {
        0, 0, 0, 0, 0, 0, 0, 0, 0,
        BRIDGE_REWIND_BIT | BRIDGE_PLAY_PAUSE_BIT,
        BRIDGE_FAST_FORWARD_BIT | BRIDGE_MUTE_BIT |
        BRIDGE_VOLUME_DOWN_BIT | BRIDGE_VOLUME_UP_BIT
    };
    assert(keyboard_report_translate_a3203(all_top_2_in, sizeof(all_top_2_in), output));
    assert_report(output, all_top_2_expected);

    /* 2.5 6 个普通按键（无功能键）：数组完全原样保留 */
    const uint8_t all_normal_in[] = {0, 0, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0};
    const uint8_t all_normal_expected[] = {0, 0, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0, 0, 0};
    assert(keyboard_report_translate_a3203(all_normal_in, sizeof(all_normal_in), output));
    assert_report(output, all_normal_expected);

    /* =========================================================================
     * 3. 修饰键 (Byte 0) 与 Apple 保留字节 (Byte 1) 透传测试
     * ========================================================================= */
    /* 所有 8 位修饰键 (Ctrl, Shift, Alt, GUI) 与保留字节组合 */
    const uint8_t mod_in[] = {0xFF, 0xAA, 0x04, 0x3A, 0, 0, 0, 0, 0x08};
    const uint8_t mod_expected[] = {
        0xFF, 0xAA, 0x04, 0, 0, 0, 0, 0, 0x08,
        BRIDGE_BRIGHTNESS_DOWN_BIT, 0
    };
    assert(keyboard_report_translate_a3203(mod_in, sizeof(mod_in), output));
    assert_report(output, mod_expected);

    /* =========================================================================
     * 4. Boot 模式（8 字节报告）兼容性测试
     * ========================================================================= */
    /* Boot 模式下无论按何种 F 键均标准透传，后 3 字节补零 */
    const uint8_t boot_in[] = {0x02, 0x00, 0x3A, 0x3B, 0x04, 0x00, 0x00, 0x00};
    const uint8_t boot_expected[] = {0x02, 0x00, 0x3A, 0x3B, 0x04, 0x00, 0x00, 0x00, 0, 0, 0};
    assert(keyboard_report_translate_a3203(boot_in, sizeof(boot_in), output));
    assert_report(output, boot_expected);

    /* =========================================================================
     * 5. 异常与边界输入测试 (keyboard_report_translate_a3203)
     * ========================================================================= */
    memset(output, 0xAA, sizeof(output));
    const uint8_t zero_report[BRIDGE_DOWNSTREAM_KEYBOARD_REPORT_LEN] = {0};

    /* 空指针校验 */
    assert(!keyboard_report_translate_a3203(NULL, 9, output));
    assert_report(output, zero_report);
    assert(!keyboard_report_translate_a3203(mod_in, sizeof(mod_in), NULL));

    /* 非法长度校验 (0, 1, 7, 10, 11, 12, 100) */
    const size_t invalid_lens[] = {0, 1, 2, 7, 10, 11, 12, 100};
    for (size_t i = 0; i < sizeof(invalid_lens) / sizeof(invalid_lens[0]); i++) {
        memset(output, 0xEE, sizeof(output));
        assert(!keyboard_report_translate_a3203(mod_in, invalid_lens[i], output));
        assert_report(output, zero_report);
    }

    /* =========================================================================
     * 6. 键盘 LED Output 报告解析测试 (keyboard_led_report_decode)
     * ========================================================================= */
    uint8_t leds = 0;

    /* 6.1 纯 1 字节 LED 数据载荷 */
    const uint8_t led_caps_on[] = {0x02};
    assert(keyboard_led_report_decode(1, led_caps_on, sizeof(led_caps_on), &leds));
    assert(leds == 0x02);

    /* 掩码 0x1F：忽略 Bits 5~7 保留对齐位 */
    const uint8_t led_masked[] = {0xFE}; /* 0xFE & 0x1F = 0x1E */
    assert(keyboard_led_report_decode(1, led_masked, sizeof(led_masked), &leds));
    assert(leds == 0x1E);

    /* 6.2 带 Report ID 前缀的 2 字节载荷 */
    const uint8_t led_with_id[] = {1, 0x05};
    assert(keyboard_led_report_decode(1, led_with_id, sizeof(led_with_id), &leds));
    assert(leds == 0x05);

    /* Report ID 不匹配 */
    assert(!keyboard_led_report_decode(2, led_with_id, sizeof(led_with_id), &leds));

    /* 6.3 异常参数 */
    assert(!keyboard_led_report_decode(1, NULL, 1, &leds));
    assert(!keyboard_led_report_decode(1, led_caps_on, 0, &leds));
    assert(!keyboard_led_report_decode(1, led_caps_on, 3, &leds));
    assert(!keyboard_led_report_decode(1, led_caps_on, sizeof(led_caps_on), NULL));

    /* =========================================================================
     * 7. A3203 电池报告解析测试 (a3203_battery_report_decode)
     * ========================================================================= */
    uint8_t battery_level = 0;
    uint8_t battery_flags = 0;

    /* 7.1 标准电量与状态 */
    const uint8_t bat_normal[] = {0x01, 75}; /* Good Battery, 75% */
    assert(a3203_battery_report_decode(bat_normal, sizeof(bat_normal), &battery_level, &battery_flags));
    assert(battery_level == 75);
    assert(battery_flags == A3203_BATTERY_GOOD_BIT);

    const uint8_t bat_charging[] = {0x03, 30}; /* Good + Charging, 30% */
    assert(a3203_battery_report_decode(bat_charging, sizeof(bat_charging), &battery_level, &battery_flags));
    assert(battery_level == 30);
    assert(battery_flags == (A3203_BATTERY_GOOD_BIT | A3203_BATTERY_CHARGING_BIT));

    const uint8_t bat_full[] = {0x05, 100}; /* Good + Fully Charged, 100% */
    assert(a3203_battery_report_decode(bat_full, sizeof(bat_full), &battery_level, &battery_flags));
    assert(battery_level == 100);
    assert(battery_flags == (A3203_BATTERY_GOOD_BIT | A3203_BATTERY_FULLY_CHARGED_BIT));

    /* 7.2 越界限幅 (0~100) 与状态位掩码 (0x07) 过滤 */
    const uint8_t bat_overflow[] = {0xFF, 150}; /* 超额电量限幅为 100, 标志位过滤为 0x07 */
    assert(a3203_battery_report_decode(bat_overflow, sizeof(bat_overflow), &battery_level, &battery_flags));
    assert(battery_level == 100);
    assert(battery_flags == A3203_BATTERY_FLAGS_VALID_MASK);

    const uint8_t bat_zero[] = {0x00, 0};
    assert(a3203_battery_report_decode(bat_zero, sizeof(bat_zero), &battery_level, &battery_flags));
    assert(battery_level == 0);
    assert(battery_flags == 0);

    /* 7.3 异常参数 */
    assert(!a3203_battery_report_decode(NULL, 2, &battery_level, &battery_flags));
    assert(!a3203_battery_report_decode(bat_normal, 1, &battery_level, &battery_flags));
    assert(!a3203_battery_report_decode(bat_normal, 3, &battery_level, &battery_flags));
    assert(!a3203_battery_report_decode(bat_normal, sizeof(bat_normal), NULL, &battery_flags));
    assert(!a3203_battery_report_decode(bat_normal, sizeof(bat_normal), &battery_level, NULL));

    printf("keyboard_report_test: all tests passed\n");
    return 0;
}
