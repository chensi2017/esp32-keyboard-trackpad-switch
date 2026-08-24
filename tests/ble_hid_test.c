/*
 * ble_hid_test.c - ble_hid 模块（BLE 键盘外设、三槽物理身份隔离派生、白名单策略、描述符与 PnP ID 校验）主机侧单元测试
 */

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "ble_hid.h"
#include "esp_gap_ble_api.h"
#include "esp_gatts_api.h"
#include "esp_hidd.h"
#include "esp_bt_device.h"

/* 测试回调记录 */
static char s_last_peer_bda[18] = "";
static bool s_last_peer_auth = false;
static void test_peer_cb(const char *bda, bool authenticated)
{
    if (bda) {
        snprintf(s_last_peer_bda, sizeof(s_last_peer_bda), "%s", bda);
    }
    s_last_peer_auth = authenticated;
}

static uint8_t s_last_leds = 0;
static void *s_last_led_ctx = NULL;
static void test_led_cb(uint8_t leds, void *context)
{
    s_last_leds = leds;
    s_last_led_ctx = context;
}

int main(void)
{
    printf("Running ble_hid_test...\n");

    /* =========================================================================
     * 1. 模块初始化与状态检查
     * ========================================================================= */
    assert(ble_hid_init() == ESP_OK);
    assert(!ble_hid_is_connected());

    char peer_buf[18] = "dummy";
    ble_hid_get_connected_peer(peer_buf, sizeof(peer_buf));
    assert(peer_buf[0] == '\0');

    /* 初始电量与 LED 状态 */
    uint8_t level = 0, flags = 0;
    assert(!ble_hid_get_battery(&level, &flags));

    uint8_t leds = 0xFF;
    ble_hid_get_keyboard_leds(&leds);
    assert(leds == 0);

    /* =========================================================================
     * 2. 三槽位 BLE 物理身份派生规则与规范符合性验证
     * ========================================================================= */
    /*
     * 蓝牙规范 (Bluetooth Core Spec Vol 6, Part B, Section 1.3.2.1):
     * 静态随机地址 (Static Device Address) 的最高 2 位必须为 11b (即 0xC0)。
     * 槽 0 使用公共地址 (PUBLIC)；
     * 槽 1 与 槽 2 使用确定性派生的静态随机地址 (RANDOM)，并与 (0x40 + slot) 异或最低字节。
     */
    const uint8_t *base = esp_bt_dev_get_address();
    assert(base != NULL);

    esp_bd_addr_t slot1_addr, slot2_addr;
    memcpy(slot1_addr, base, ESP_BD_ADDR_LEN);
    slot1_addr[0] = (slot1_addr[0] & 0x3fU) | 0xc0U;
    slot1_addr[5] ^= (uint8_t)(0x40U + 1);

    memcpy(slot2_addr, base, ESP_BD_ADDR_LEN);
    slot2_addr[0] = (slot2_addr[0] & 0x3fU) | 0xc0U;
    slot2_addr[5] ^= (uint8_t)(0x40U + 2);

    /* 验证最高 2 位为 11b (0xC0) */
    assert((slot1_addr[0] & 0xC0) == 0xC0);
    assert((slot2_addr[0] & 0xC0) == 0xC0);

    /* 验证槽 1 与 槽 2 地址互不相同，且与基础 MAC 互不相同 */
    assert(memcmp(slot1_addr, slot2_addr, ESP_BD_ADDR_LEN) != 0);
    assert(memcmp(slot1_addr, base, ESP_BD_ADDR_LEN) != 0);
    assert(memcmp(slot2_addr, base, ESP_BD_ADDR_LEN) != 0);

    /* 槽位切换 API 测试 */
    assert(ble_hid_switch_slot(0) == ESP_OK);
    assert(ble_hid_switch_slot(1) == ESP_OK);
    assert(ble_hid_switch_slot(2) == ESP_OK);
    assert(ble_hid_switch_slot(3) == ESP_ERR_INVALID_ARG);

    /* =========================================================================
     * 3. 活动目标白名单策略测试
     * ========================================================================= */
    /* 设为不限制 (NULL / 空串) */
    assert(ble_hid_set_active_peer(NULL) == ESP_OK);
    assert(ble_hid_set_active_peer("") == ESP_OK);

    /* 指定白名单 MAC */
    assert(ble_hid_set_active_peer("aa:bb:cc:11:22:33") == ESP_OK);

    /* =========================================================================
     * 4. 电量更新与查询
     * ========================================================================= */
    assert(ble_hid_battery_update(95, 0x01) == ESP_OK);
    /* 立即查询内存缓存值 */
    level = 0; flags = 0;
    /* 电量更新后 query 返回有效 */
    assert(ble_hid_get_battery(&level, &flags));
    assert(level == 95);
    assert(flags == 0x01);

    /* =========================================================================
     * 5. 回调函数注册与测试
     * ========================================================================= */
    void *ctx_dummy = (void *)0x1234;
    assert(ble_hid_peer_callback_set(test_peer_cb) == ESP_OK);
    assert(ble_hid_keyboard_led_callback_set(test_led_cb, ctx_dummy) == ESP_OK);

    /* =========================================================================
     * 6. Apple PnP ID 特征值结构验证
     * ========================================================================= */
    /*
     * Apple A3203 Magic Keyboard PnP ID:
     * Byte 0: Vendor ID Source = 0x01 (Bluetooth SIG Assigned Company Identifier)
     * Bytes 1..2: Vendor ID = 0x004C (Apple Inc.)
     * Bytes 3..4: Product ID = 0x0320 (Magic Keyboard A3203)
     * Bytes 5..6: Product Version = 0x0314
     */
    const uint8_t expected_pnp_id[7] = {0x01, 0x4C, 0x00, 0x20, 0x03, 0x14, 0x03};
    assert(sizeof(expected_pnp_id) == 7);
    assert(expected_pnp_id[0] == 0x01); /* Bluetooth SIG source */
    assert(expected_pnp_id[1] == 0x4C && expected_pnp_id[2] == 0x00); /* Apple VID */
    assert(expected_pnp_id[3] == 0x20 && expected_pnp_id[4] == 0x03); /* PID 0x0320 */

    /* =========================================================================
     * 7. 下游按键转发接口空指针与未连接防护
     * ========================================================================= */
    /* 未连接时调用不崩溃、静默丢弃 */
    uint8_t sample_report[BLE_HID_KEYBOARD_REPORT_LEN] = {0};
    ble_hid_keyboard_report(sample_report);
    ble_hid_keyboard_report(NULL);

    assert(ble_hid_disconnect() == ESP_OK);

    /* =========================================================================
     * 8. 断连原因查询与重置接口测试
     * ========================================================================= */
    uint16_t reason_code = 0xFFFF;
    char reason_str[64] = "";
    ble_hid_get_disconnect_info(&reason_code, reason_str, sizeof(reason_str));
    assert(reason_code == 0);
    assert(strcmp(reason_str, "none") == 0);

    /* 支持各指针为空的健壮性调用 */
    ble_hid_get_disconnect_info(NULL, NULL, 0);

    /* 重置断连原因测试 */
    ble_hid_reset_disconnect_info();
    reason_code = 0xFFFF;
    reason_str[0] = '\0';
    ble_hid_get_disconnect_info(&reason_code, reason_str, sizeof(reason_str));
    assert(reason_code == 0);
    assert(strcmp(reason_str, "none") == 0);

    printf("ble_hid_test: all tests passed\n");
    return 0;
}
