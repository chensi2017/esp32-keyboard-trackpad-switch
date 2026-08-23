/*
 * bt_scan_test.c - bt_scan 模块（蓝牙扫描、设备发现、COD 解析、设备列表管理与名字队列）主机侧单元测试
 */

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "bt_scan.h"
#include "esp_gap_bt_api.h"

/* Mock GAP 回调指针 */
esp_bt_gap_cb_t g_mock_bt_gap_cb = NULL;

/* 记录使用者回调通知 */
static bt_scan_device_t s_last_notified_dev;
static size_t s_notify_count = 0;

static void test_on_device_cb(const bt_scan_device_t *dev)
{
    if (dev) {
        s_last_notified_dev = *dev;
        s_notify_count++;
    }
}

/* 记录 bt_conn_gap_event 转发 */
static size_t s_conn_gap_event_count = 0;
void bt_conn_gap_event(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param)
{
    (void)event;
    (void)param;
    s_conn_gap_event_count++;
}

int main(void)
{
    printf("Running bt_scan_test...\n");

    /* =========================================================================
     * 1. 模块初始化
     * ========================================================================= */
    assert(bt_scan_init(test_on_device_cb) == ESP_OK);
    assert(g_mock_bt_gap_cb != NULL);

    /* 启动扫描与停止扫描 */
    assert(bt_scan_start() == ESP_OK);
    assert(bt_scan_get_device_count() == 0);
    assert(bt_scan_stop() == ESP_OK);

    /* =========================================================================
     * 2. COD（Class of Device）解析与设备发现事件处理 (ESP_BT_GAP_DISC_RES_EVT)
     * ========================================================================= */
    /*
     * 2.1 发现 Apple Magic Keyboard：
     * Major = Peripheral (0x05 << 8 = 0x0500),
     * Minor = Keyboard (0x10 << 2 = 0x0040),
     * Service = none
     * Total COD = 0x002540 (or standard peripheral keyboard COD)
     */
    uint32_t keyboard_cod = (ESP_BT_COD_MAJOR_DEV_PERIPHERAL << 8) |
                            (ESP_BT_COD_MINOR_PERIPHERAL_KEYBOARD << 2);
    int8_t keyboard_rssi = -55;
    char keyboard_name[] = "Magic Keyboard";

    esp_bt_gap_dev_prop_t props_kbd[3];
    props_kbd[0].type = ESP_BT_GAP_DEV_PROP_BDNAME;
    props_kbd[0].val = keyboard_name;
    props_kbd[0].len = strlen(keyboard_name);

    props_kbd[1].type = ESP_BT_GAP_DEV_PROP_COD;
    props_kbd[1].val = &keyboard_cod;
    props_kbd[1].len = sizeof(keyboard_cod);

    props_kbd[2].type = ESP_BT_GAP_DEV_PROP_RSSI;
    props_kbd[2].val = &keyboard_rssi;
    props_kbd[2].len = sizeof(keyboard_rssi);

    esp_bt_gap_cb_param_t param_kbd;
    memset(&param_kbd, 0, sizeof(param_kbd));
    param_kbd.disc_res.bda[0] = 0x4C;
    param_kbd.disc_res.bda[1] = 0x82;
    param_kbd.disc_res.bda[2] = 0x0C;
    param_kbd.disc_res.bda[3] = 0x1C;
    param_kbd.disc_res.bda[4] = 0x60;
    param_kbd.disc_res.bda[5] = 0x6D;
    param_kbd.disc_res.num_prop = 3;
    param_kbd.disc_res.prop = props_kbd;

    s_notify_count = 0;
    g_mock_bt_gap_cb(ESP_BT_GAP_DISC_RES_EVT, &param_kbd);

    assert(s_notify_count == 1);
    assert(strcmp(s_last_notified_dev.bda, "4c:82:0c:1c:60:6d") == 0);
    assert(s_last_notified_dev.has_name == true);
    assert(strcmp(s_last_notified_dev.name, "Magic Keyboard") == 0);
    assert(s_last_notified_dev.has_cod == true);
    assert(strcmp(s_last_notified_dev.major, "Peripheral") == 0);
    assert(strcmp(s_last_notified_dev.minor, "Keyboard") == 0);
    assert(strcmp(s_last_notified_dev.srvc, "none") == 0);
    assert(s_last_notified_dev.has_rssi == true);
    assert(s_last_notified_dev.rssi == -55);
    assert(bt_scan_get_device_count() == 1);

    /*
     * 2.2 发现带有多种服务与各类子类别的设备：
     * Major = Phone (0x02 << 8)
     * Service = Audio (0x200000) + Telephony (0x400000)
     */
    uint32_t phone_cod = (ESP_BT_COD_MAJOR_DEV_PHONE << 8) |
                         ESP_BT_COD_SRVC_AUDIO | ESP_BT_COD_SRVC_TELEPHONY;
    int8_t phone_rssi = -72;

    esp_bt_gap_dev_prop_t props_phone[2];
    props_phone[0].type = ESP_BT_GAP_DEV_PROP_COD;
    props_phone[0].val = &phone_cod;
    props_phone[0].len = sizeof(phone_cod);

    props_phone[1].type = ESP_BT_GAP_DEV_PROP_RSSI;
    props_phone[1].val = &phone_rssi;
    props_phone[1].len = sizeof(phone_rssi);

    esp_bt_gap_cb_param_t param_phone;
    memset(&param_phone, 0, sizeof(param_phone));
    param_phone.disc_res.bda[0] = 0xAA;
    param_phone.disc_res.bda[1] = 0xBB;
    param_phone.disc_res.bda[2] = 0xCC;
    param_phone.disc_res.bda[3] = 0x11;
    param_phone.disc_res.bda[4] = 0x22;
    param_phone.disc_res.bda[5] = 0x33;
    param_phone.disc_res.num_prop = 2;
    param_phone.disc_res.prop = props_phone;

    g_mock_bt_gap_cb(ESP_BT_GAP_DISC_RES_EVT, &param_phone);
    assert(bt_scan_get_device_count() == 2);
    assert(strcmp(s_last_notified_dev.bda, "aa:bb:cc:11:22:33") == 0);
    assert(s_last_notified_dev.has_name == false);
    assert(strcmp(s_last_notified_dev.major, "Phone") == 0);
    assert(strcmp(s_last_notified_dev.srvc, "Audio+Telephony") == 0);

    /*
     * 2.3 验证所有主要设备类别 (Major Device Class):
     * Misc, Computer, LAN/NAP, Audio/Video, Imaging, Wearable, Toy, Health, Unknown
     */
    const struct {
        uint32_t major_cod;
        const char *expected_name;
    } major_cases[] = {
        {ESP_BT_COD_MAJOR_DEV_MISC, "Misc"},
        {ESP_BT_COD_MAJOR_DEV_COMPUTER, "Computer"},
        {ESP_BT_COD_MAJOR_DEV_LAN_NAP, "LAN/NAP"},
        {ESP_BT_COD_MAJOR_DEV_AV, "Audio/Video"},
        {ESP_BT_COD_MAJOR_DEV_IMAGING, "Imaging"},
        {ESP_BT_COD_MAJOR_DEV_WEARABLE, "Wearable"},
        {ESP_BT_COD_MAJOR_DEV_TOY, "Toy"},
        {ESP_BT_COD_MAJOR_DEV_HEALTH, "Health"},
        {ESP_BT_COD_MAJOR_DEV_UNCLASSIFIED, "Unknown"},
    };

    for (size_t i = 0; i < sizeof(major_cases) / sizeof(major_cases[0]); i++) {
        uint32_t cod = major_cases[i].major_cod << 8;
        esp_bt_gap_dev_prop_t p;
        p.type = ESP_BT_GAP_DEV_PROP_COD;
        p.val = &cod;
        p.len = sizeof(cod);

        esp_bt_gap_cb_param_t param;
        memset(&param, 0, sizeof(param));
        param.disc_res.bda[0] = 0x10;
        param.disc_res.bda[5] = (uint8_t)(i + 1);
        param.disc_res.num_prop = 1;
        param.disc_res.prop = &p;

        g_mock_bt_gap_cb(ESP_BT_GAP_DISC_RES_EVT, &param);
        assert(strcmp(s_last_notified_dev.major, major_cases[i].expected_name) == 0);
    }

    /*
     * 2.4 验证外设子类别 (Peripheral Minor Device Class):
     * Pointing, Combo, Joystick, Gamepad, Remote Ctrl, Sensing, Digitizing Tablet,
     * Card Reader, Digital Pen, Hand Scanner, Hand Gestural
     */
    const struct {
        uint32_t minor_cod;
        const char *expected_name;
    } minor_cases[] = {
        {ESP_BT_COD_MINOR_PERIPHERAL_POINTING, "Pointing"},
        {ESP_BT_COD_MINOR_PERIPHERAL_COMBO, "Keyb+Pointing"},
        {ESP_BT_COD_MINOR_PERIPHERAL_JOYSTICK, "Joystick"},
        {ESP_BT_COD_MINOR_PERIPHERAL_GAMEPAD, "Gamepad"},
        {ESP_BT_COD_MINOR_PERIPHERAL_REMOTE_CONTROL, "Remote Ctrl"},
        {ESP_BT_COD_MINOR_PERIPHERAL_SENSING_DEVICE, "Sensing"},
        {ESP_BT_COD_MINOR_PERIPHERAL_DIGITIZING_TABLET, "Digitizing Tablet"},
        {ESP_BT_COD_MINOR_PERIPHERAL_CARD_READER, "Card Reader"},
        {ESP_BT_COD_MINOR_PERIPHERAL_DIGITAL_PAN, "Digital Pen"},
        {ESP_BT_COD_MINOR_PERIPHERAL_HAND_SCANNER, "Hand Scanner"},
        {ESP_BT_COD_MINOR_PERIPHERAL_HAND_GESTURAL_INPUT, "Hand Gestural"},
    };

    for (size_t i = 0; i < sizeof(minor_cases) / sizeof(minor_cases[0]); i++) {
        uint32_t cod = (ESP_BT_COD_MAJOR_DEV_PERIPHERAL << 8) | (minor_cases[i].minor_cod << 2);
        esp_bt_gap_dev_prop_t p;
        p.type = ESP_BT_GAP_DEV_PROP_COD;
        p.val = &cod;
        p.len = sizeof(cod);

        esp_bt_gap_cb_param_t param;
        memset(&param, 0, sizeof(param));
        param.disc_res.bda[0] = 0x20;
        param.disc_res.bda[5] = (uint8_t)(i + 1);
        param.disc_res.num_prop = 1;
        param.disc_res.prop = &p;

        g_mock_bt_gap_cb(ESP_BT_GAP_DISC_RES_EVT, &param);
        assert(strcmp(s_last_notified_dev.minor, minor_cases[i].expected_name) == 0);
    }

    /* =========================================================================
     * 3. 名字补全事件测试 (ESP_BT_GAP_READ_REMOTE_NAME_EVT)
     * ========================================================================= */
    /* 模拟手机设备 0xAA.. 广播没带名字，随后名字请求返回 */
    esp_bt_gap_cb_param_t param_name_res;
    memset(&param_name_res, 0, sizeof(param_name_res));
    param_name_res.read_rmt_name.stat = ESP_BT_STATUS_SUCCESS;
    param_name_res.read_rmt_name.bda[0] = 0xAA;
    param_name_res.read_rmt_name.bda[1] = 0xBB;
    param_name_res.read_rmt_name.bda[2] = 0xCC;
    param_name_res.read_rmt_name.bda[3] = 0x11;
    param_name_res.read_rmt_name.bda[4] = 0x22;
    param_name_res.read_rmt_name.bda[5] = 0x33;
    snprintf((char *)param_name_res.read_rmt_name.rmt_name,
             sizeof(param_name_res.read_rmt_name.rmt_name),
             "iPhone 15 Pro");

    g_mock_bt_gap_cb(ESP_BT_GAP_READ_REMOTE_NAME_EVT, &param_name_res);
    assert(s_last_notified_dev.is_name_report == true);
    assert(s_last_notified_dev.has_name == true);
    assert(strcmp(s_last_notified_dev.name, "iPhone 15 Pro") == 0);

    /* 验证设备列表中的该设备已合并名字并保留了之前的 COD */
    bt_scan_device_t merged_dev;
    assert(bt_scan_get_device(1, &merged_dev) == ESP_OK);
    assert(strcmp(merged_dev.name, "iPhone 15 Pro") == 0);
    assert(strcmp(merged_dev.major, "Phone") == 0);

    /* =========================================================================
     * 4. 设备列表容量与检索 API 测试
     * ========================================================================= */
    bt_scan_clear_devices();
    assert(bt_scan_get_device_count() == 0);

    /* 填充达到上限 BT_SCAN_MAX_DEVICES (32) */
    for (size_t i = 0; i < BT_SCAN_MAX_DEVICES + 5; i++) {
        esp_bt_gap_cb_param_t param;
        memset(&param, 0, sizeof(param));
        param.disc_res.bda[0] = 0xF0;
        param.disc_res.bda[5] = (uint8_t)i;
        g_mock_bt_gap_cb(ESP_BT_GAP_DISC_RES_EVT, &param);
    }
    assert(bt_scan_get_device_count() == BT_SCAN_MAX_DEVICES);

    /* 批量拷贝检索 */
    bt_scan_device_t dev_arr[BT_SCAN_MAX_DEVICES];
    size_t count = BT_SCAN_MAX_DEVICES;
    assert(bt_scan_get_devices(dev_arr, &count) == ESP_OK);
    assert(count == BT_SCAN_MAX_DEVICES);

    /* 边界条件 */
    assert(bt_scan_get_device(BT_SCAN_MAX_DEVICES, &merged_dev) == ESP_ERR_INVALID_ARG);
    assert(bt_scan_get_device(0, NULL) == ESP_ERR_INVALID_ARG);
    assert(bt_scan_get_devices(NULL, &count) == ESP_ERR_INVALID_ARG);
    assert(bt_scan_get_devices(dev_arr, NULL) == ESP_ERR_INVALID_ARG);

    /* =========================================================================
     * 5. GAP 配对事件转发测试 (PIN, CFM, KEY, AUTH)
     * ========================================================================= */
    s_conn_gap_event_count = 0;
    esp_bt_gap_cb_param_t gap_ev_param;
    memset(&gap_ev_param, 0, sizeof(gap_ev_param));

    g_mock_bt_gap_cb(ESP_BT_GAP_PIN_REQ_EVT, &gap_ev_param);
    g_mock_bt_gap_cb(ESP_BT_GAP_CFM_REQ_EVT, &gap_ev_param);
    g_mock_bt_gap_cb(ESP_BT_GAP_KEY_NOTIF_EVT, &gap_ev_param);
    g_mock_bt_gap_cb(ESP_BT_GAP_KEY_REQ_EVT, &gap_ev_param);
    g_mock_bt_gap_cb(ESP_BT_GAP_AUTH_CMPL_EVT, &gap_ev_param);

    assert(s_conn_gap_event_count == 5);

    printf("bt_scan_test: all tests passed\n");
    return 0;
}
