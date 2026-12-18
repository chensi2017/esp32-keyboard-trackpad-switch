/* Modified 2026-12-17 for dual-input connections and synchronized BOOT switching. */
/*
 * ble_hid.c - BLE HID 键盘外设模块的实现（基于 ESP-IDF esp_hidd 组件）
 *
 * 让 ESP32 对外扮演一把 Apple Magic Keyboard A3203 的 BLE HID 键盘。
 * 经典蓝牙那边（bt_conn）连上 Magic Keyboard 后，把翻译好的 11 字节按键
 * 报告通过 ble_hid_keyboard_report() 转过来，这里用 esp_hidd 的 GATT Notify
 * 发给 Mac。
 *
 * 【为什么用 esp_hidd】
 * esp_hidd 会创建完整的 HID-over-GATT profile（HID / Battery / Device Info 服务），
 * 并注入 Apple PnP ID。再配合 "PnP 来源改写为 Bluetooth SIG" + "广播用 128 位 HID UUID"，
 * macOS 才会把它识别成 Apple 键盘并显示出来。
 *
 * 【广播策略】
 * 等三个条件都满足才开广播：HID profile 已启动、广播数据已配置、扫描响应已配置。
 * 广播包里放 128 位 HID UUID + 键盘外观；设备名放 scan response（31 字节放不下）。
 *
 * 【安全】
 * 采用 Secure Connections + MITM + Bonding。为免人工介入，SEC_REQ 与 Numeric
 * Comparison 一律自动接受（Just Works / 自动确认），配对全程无感。
 * bond 持久化到 NVS，Mac 重连免配对。
 */

#include <string.h>
#include <stdio.h>
#include <inttypes.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_bt_device.h"
#include "esp_gap_ble_api.h"
#include "esp_gatts_api.h"
#include "esp_hidd.h"
#include "esp_hidd_gatts.h"
#include "ble_hid.h"
#include "keyboard_report.h"
#include "hid_open.h"
#ifdef ESP_PLATFORM
#include "ble_scan.h"
#include "bt_conn.h"
#endif

static const char *TAG = "ble_hid";

#define BLE_HID_APP_ID 0
#define BLE_HID_REPORT_MAP_INDEX 0
#define BLE_HID_PNP_ID_LEN 7

#define BLE_HID_DEVICE_NAME "ESP32-Input-Bridge"

/* 电量异步写入队列的深度（只保留最新一份，电平触发） */
#define BLE_HID_BATTERY_QUEUE_LEN 1
/* 电量写入任务栈大小（字节） */
#define BLE_HID_BATTERY_TASK_STACK 2048
/* 电量写入任务优先级 */
#define BLE_HID_BATTERY_TASK_PRIORITY 4

/* ---- 运行状态（互斥锁保护） ---- */
static SemaphoreHandle_t s_lock = NULL;
static SemaphoreHandle_t s_tx_lock = NULL;
#define INPUT_QUEUE_LENGTH 64
typedef struct {
    uint32_t generation;
    uint8_t id, length, data[11];
} input_frame_t;
static QueueHandle_t s_input_queue;
static uint32_t s_input_generation;
static uint32_t s_tx_sent, s_tx_errors, s_queue_overflows;
static bool s_tx_busy;
static void input_task(void *arg);
static esp_err_t transmit_input(uint8_t id, const uint8_t *report, size_t length, bool releasing);
static esp_hidd_dev_t *s_hid_dev = NULL;
static bool s_profile_started = false;
static bool s_adv_data_ready = false;
static bool s_scan_rsp_ready = false;
static bool s_adv_starting = false;
static bool s_advertising = false;
static bool s_connected = false;
static bool s_authenticated = false;
static bool s_input_suspended = false;
static bool s_hid_configured, s_input_ready, s_transport_seen;
static uint8_t s_subscription_mask;
static uint16_t s_input_ccc[3];
static uint32_t s_connected_ms, s_authenticated_ms, s_first_error_ms, s_last_error_ms, s_last_success_ms;
static uint32_t s_conf_errors;
static bool s_congested;
static uint32_t s_error_window, s_auto_recoveries;
static unsigned s_recovery_streak;
static uint32_t link_now_ms(void)
{
#ifdef ESP_PLATFORM
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
#else
    return 0;
#endif
}
static void reset_hid_readiness_locked(void)
{
    s_hid_configured = s_input_ready = false;
    s_subscription_mask = 0;
    s_congested = false;
    s_connected_ms = link_now_ms();
    s_error_window = 0;
}
static void update_hid_readiness_locked(void)
{
    if (!s_input_ready && s_connected && s_authenticated && !s_input_suspended && s_hid_configured) {
        /* Release both reports before admitting fresh input in this session. */
        input_frame_t zero = {.generation=s_input_generation, .id=1, .length=11};
        if (s_input_queue) {
            xQueueReset(s_input_queue);
            xQueueSend(s_input_queue, &zero, 0);
            zero.id=2; zero.length=7;
            xQueueSend(s_input_queue, &zero, 0);
        }
        s_input_ready = true;
        ESP_LOGI(TAG, "Mac HID input ready (subscriptions=0x%02x)", s_subscription_mask);
    }
}

/* 当前连接信息与"活动目标"策略 */
static esp_gatt_if_t s_gatts_if = ESP_GATT_IF_NONE;
static uint16_t s_conn_id = 0;
static esp_bd_addr_t s_conn_raw_bda = { 0 }; /* 当前连接的 Mac 原始 6 字节地址 */
static char s_conn_bda[18] = "";             /* 当前连接的 Mac 的 BLE 地址 */
static char s_active_peer[18] = "";          /* 活动目标 BLE 地址，空串=不限制 */
static ble_hid_peer_callback_t s_peer_cb = NULL; /* 对端配对事件回调 */

/* 断连诊断 */
static uint16_t s_last_disconnect_reason = 0;
static char s_last_disconnect_reason_str[64] = "none";

/* 电量与键盘 LED 状态（互斥锁保护） */
static QueueHandle_t s_battery_queue = NULL;
static bool s_battery_valid = false;
static uint8_t s_battery_level = 100;
static uint8_t s_battery_flags = 0;
/* Battery Service 电量特征值句柄（0=尚未捕获），用于直接写回 GATT 属性表 */
static uint16_t s_battery_level_handle = 0;
static uint8_t s_keyboard_leds = 0; /* Mac 最近一次下发的 LED 掩码（bit 1 = Caps Lock） */
static ble_hid_keyboard_led_callback_t s_led_cb = NULL;
static void *s_led_cb_ctx = NULL;

/* 多槽位 BLE 身份隔离：
 * 槽 0 用公共地址；槽 1/2 用派生的静态随机地址，防止旧 Mac 抢连其它槽位 */
static bool s_identity_ready = true;
static bool s_radio_owned, s_identity_requested, s_adv_stopping;
static bool s_slot_selected, s_switch_disconnect_issued;
static uint8_t s_requested_slot;
static void radio_maintenance_step(void);
static void radio_task(void *arg);
static uint8_t s_pending_identity = 0xFF; /* 0xFF=无待切身份 */

/* 把 6 字节 BLE 地址转成 "aa:bb:cc:dd:ee:ff" 字符串 */
static void bda_to_str(const uint8_t *bda, char *buf, size_t len)
{
    snprintf(buf, len, "%02x:%02x:%02x:%02x:%02x:%02x",
             bda[0], bda[1], bda[2], bda[3], bda[4], bda[5]);
}

/* 把 HCI/GATT 断开原因代码转为可读描述 */
static const char *gatt_disconnect_reason_str(uint16_t reason)
{
    switch (reason) {
    case 0x08: return "Connection Timeout (0x08)";
    case 0x13: return "Remote User Terminated (0x13)";
    case 0x16: return "Local Host Terminated (0x16)";
    case 0x22: return "LMP Response Timeout (0x22)";
    case 0x28: return "Instant Passed (0x28)";
    case 0x3e: return "Connection Failed to Establish (0x3e)";
    case 0x0100: return "Connection Cancel (0x100)";
    default: return "Other";
    }
}


/*
 * 电量异步写入任务：
 * 上游键盘的电量是状态量而非事件流，队列里永远只留最新一份（电平触发优化），
 * 排空后续更新只取最新值，再调用 esp_hidd_dev_battery_set() 写入 BLE Battery Service。
 * 放在独立任务里执行，避免在蓝牙事件回调里做可能阻塞的 GATT 操作。
 */
static void battery_task(void *arg)
{
    (void)arg;
    uint8_t level;

    for (;;) {
        if (xQueueReceive(s_battery_queue, &level, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        /* 排空队列，只保留最新一份电量 */
        uint8_t newer;
        while (xQueueReceive(s_battery_queue, &newer, 0) == pdTRUE) {
            level = newer;
        }

        esp_hidd_dev_t *dev = NULL;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        dev = s_hid_dev;
        xSemaphoreGive(s_lock);

        esp_err_t err = dev == NULL ? ESP_ERR_INVALID_STATE :
            esp_hidd_dev_battery_set(dev, level);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "battery set %u%% failed: %s", level,
                     esp_err_to_name(err));
        } else {
            ESP_LOGI(TAG, "battery set to %u%%", level);
        }

        /*
         * esp_hidd 的 battery_set 只把电量缓存到内存并依赖 Mac 订阅 CCC 才发
         * Indicate，从不调用 esp_ble_gatts_set_attr_value() 写回 GATT 属性表。
         * macOS 是通过 GATT Read 读取 Battery Level 特征值的，属性表里始终是
         * 初始化时的 100%。这里显式写回属性值，Mac 才能读到真实电量。
         */
        xSemaphoreTake(s_lock, portMAX_DELAY);
        uint16_t attr_handle = s_battery_level_handle;
        xSemaphoreGive(s_lock);
        if (attr_handle != 0) {
            esp_err_t attr_err = esp_ble_gatts_set_attr_value(attr_handle, 1, &level);
            if (attr_err != ESP_OK) {
                ESP_LOGW(TAG, "battery attr set %u%% failed: %s", level,
                         esp_err_to_name(attr_err));
            }
        }
    }
}

/* ---- 11 字节 Apple 风格键盘报告描述符（Report ID 1，输出 1 字节 LED） ---- */
static const uint8_t keyboard_report_map[] = {
    0x05, 0x01,       /* Usage Page (Generic Desktop) */
    0x09, 0x06,       /* Usage (Keyboard) */
    0xA1, 0x01,       /* Collection (Application) */
    0x85, 0x01,       /*   Report ID (1) */
    0x05, 0x07,       /*   Usage Page (Keyboard/Keypad) */
    0x15, 0x00,       /*   Logical Minimum (0) */
    0x25, 0x01,       /*   Logical Maximum (1) */
    0x19, 0xE0,       /*   Usage Minimum (Left Control) */
    0x29, 0xE7,       /*   Usage Maximum (Right GUI) */
    0x75, 0x01,       /*   Report Size (1) */
    0x95, 0x08,       /*   Report Count (8) */
    0x81, 0x02,       /*   Input (Data, Variable, Absolute) -> Byte 0: Modifiers */
    0x95, 0x05,       /*   Report Count (5) */
    0x75, 0x01,       /*   Report Size (1) */
    0x05, 0x08,       /*   Usage Page (LEDs) */
    0x19, 0x01,       /*   Usage Minimum (Num Lock) */
    0x29, 0x05,       /*   Usage Maximum (Kana) */
    0x91, 0x02,       /*   Output (Data, Variable, Absolute) -> Output: 5 LEDs */
    0x95, 0x01,       /*   Report Count (1) */
    0x75, 0x03,       /*   Report Size (3) */
    0x91, 0x03,       /*   Output (Constant, Variable, Absolute) -> Padding */
    0x95, 0x08,       /*   Report Count (8) */
    0x75, 0x01,       /*   Report Size (1) */
    0x15, 0x00,       /*   Logical Minimum (0) */
    0x25, 0x01,       /*   Logical Maximum (1) */
    0x06, 0x00, 0xFF, /*   Usage Page (Apple Vendor, 0xff00) */
    0x09, 0x03,       /*   Usage (3) */
    0x81, 0x03,       /*   Input (Constant, Variable, Absolute) -> Byte 1: Reserved */
    0x95, 0x06,       /*   Report Count (6) */
    0x75, 0x08,       /*   Report Size (8) */
    0x15, 0x00,       /*   Logical Minimum (0) */
    0x25, 0x65,       /*   Logical Maximum (101) */
    0x05, 0x07,       /*   Usage Page (Keyboard/Keypad) */
    0x19, 0x00,       /*   Usage Minimum (Reserved) */
    0x29, 0x65,       /*   Usage Maximum (Keyboard Application) */
    0x81, 0x00,       /*   Input (Data, Array, Absolute) -> Bytes 2..7: 6-Key Array */
    0x95, 0x01,       /*   Report Count (1) */
    0x75, 0x01,       /*   Report Size (1) */
    0x15, 0x00,       /*   Logical Minimum (0) */
    0x25, 0x01,       /*   Logical Maximum (1) */
    0x05, 0x0C,       /*   Usage Page (Consumer) */
    0x09, 0x00,       /*   Usage (Undefined) */
    0x81, 0x01,       /*   Input (Constant): byte 8 bit 0 */
    0x95, 0x01,       /*   Report Count (1) */
    0x75, 0x01,       /*   Report Size (1) */
    0x06, 0x01, 0xFF, /*   Usage Page (Apple Vendor Keyboard, 0xff01) */
    0x09, 0x03,       /*   Usage (Fn/Globe) */
    0x81, 0x02,       /*   Input (Data, Variable): byte 8 bit 1 (Fn/Globe) */
    0x05, 0x0C,       /*   Usage Page (Consumer) */
    0x09, 0x00,       /*   Usage (Undefined) */
    0x95, 0x01,       /*   Report Count (1) */
    0x75, 0x01,       /*   Report Size (1) */
    0x81, 0x01,       /*   Input (Constant): byte 8 bit 2 */
    0x0A, 0x9E, 0x01, /*   Usage (AL Terminal Lock/Screensaver, 0x019e) */
    0x95, 0x01,       /*   Report Count (1) */
    0x75, 0x01,       /*   Report Size (1) */
    0x81, 0x02,       /*   Input (Data, Variable): byte 8 bit 3 */
    0x95, 0x01,       /*   Report Count (1) */
    0x75, 0x04,       /*   Report Size (4) */
    0x81, 0x03,       /*   Input (Constant): byte 8 bits 4-7 */
    0x06, 0x01, 0xFF, /*   Usage Page (Apple Vendor Keyboard, 0xff01) */
    0x09, 0x20,       /*   Usage (Brightness Up): byte 9 bit 0 */
    0x09, 0x21,       /*   Usage (Brightness Down): byte 9 bit 1 */
    0x15, 0x00,       /*   Logical Minimum (0) */
    0x25, 0x01,       /*   Logical Maximum (1) */
    0x75, 0x01,       /*   Report Size (1) */
    0x95, 0x02,       /*   Report Count (2) */
    0x81, 0x02,       /*   Input (Data, Variable, Absolute) */
    0x95, 0x01,       /*   Report Count (1) */
    0x05, 0x0C,       /*   Usage Page (Consumer) */
    0x0A, 0x9F, 0x02, /*   Usage (AC Desktop Show All Windows): byte 9 bit 2 */
    0x81, 0x02,       /*   Input (Data, Variable, Absolute) */
    0x0A, 0x21, 0x02, /*   Usage (AC Search): byte 9 bit 3 */
    0x81, 0x02,       /*   Input (Data, Variable, Absolute) */
    0x09, 0xCF,       /*   Usage (Voice Command): byte 9 bit 4 */
    0x81, 0x02,       /*   Input (Data, Variable, Absolute) */
    0x05, 0x01,       /*   Usage Page (Generic Desktop) */
    0x09, 0x9B,       /*   Usage (System Do Not Disturb): byte 9 bit 5 */
    0x81, 0x02,       /*   Input (Data, Variable, Absolute) */
    0x05, 0x0C,       /*   Usage Page (Consumer) */
    0x09, 0xB4,       /*   Usage (Rewind): byte 9 bit 6 */
    0x81, 0x02,       /*   Input (Data, Variable, Absolute) */
    0x09, 0xCD,       /*   Usage (Play/Pause): byte 9 bit 7 */
    0x81, 0x02,       /*   Input (Data, Variable, Absolute) */
    0x09, 0xB3,       /*   Usage (Fast Forward): byte 10 bit 0 */
    0x81, 0x02,       /*   Input (Data, Variable, Absolute) */
    0x09, 0xE2,       /*   Usage (Mute): byte 10 bit 1 */
    0x81, 0x02,       /*   Input (Data, Variable, Absolute) */
    0x09, 0xEA,       /*   Usage (Volume Decrement): byte 10 bit 2 */
    0x81, 0x02,       /*   Input (Data, Variable, Absolute) */
    0x09, 0xE9,       /*   Usage (Volume Increment): byte 10 bit 3 */
    0x81, 0x02,       /*   Input (Data, Variable, Absolute) */
    0x95, 0x01,       /*   Report Count (1) */
    0x75, 0x04,       /*   Report Size (4) */
    0x81, 0x03,       /*   Input (Constant): byte 10 bits 4-7 */
    0xC0,             /* End keyboard collection */

    /* Standard relative mouse, Report ID 2: five buttons, signed 16-bit X/Y,
     * vertical wheel and horizontal pan.
     * Keep it in the same HID service, with an independent Report Reference. */
    0x05, 0x01,       /* Generic Desktop */
    0x09, 0x02,       /* Mouse */
    0xA1, 0x01,       /* Application */
    0x85, 0x02,       /* Report ID 2 */
    0x09, 0x01,       /* Pointer */
    0xA1, 0x00,       /* Physical */
    0x05, 0x09,       /* Buttons */
    0x19, 0x01, 0x29, 0x05,
    0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x05,
    0x81, 0x02,       /* Five button bits */
    0x75, 0x03, 0x95, 0x01,
    0x81, 0x03,       /* Three padding bits */
    0x05, 0x01,
    0x09, 0x30, 0x09, 0x31,
    0x16, 0x01, 0x80, /* Logical minimum -32767 */
    0x26, 0xFF, 0x7F, /* Logical maximum 32767 */
    0x75, 0x10, 0x95, 0x02,
    0x81, 0x06,       /* Relative X/Y */
    0x09, 0x38,       /* Wheel */
    0x15, 0x81, 0x25, 0x7f,
    0x75, 0x08, 0x95, 0x01, 0x81, 0x06,
    0x05, 0x0c, 0x0a, 0x38, 0x02, /* Consumer AC Pan */
    0x81, 0x06,
    0xC0, 0xC0,
};

static esp_hid_raw_report_map_t report_maps[] = {
    { .data = keyboard_report_map, .len = sizeof(keyboard_report_map) },
};

/* 设备配置：克隆 A3203 的 VID/PID，让 macOS 走 Apple 键盘处理路径 */
static const esp_hid_device_config_t device_config = {
    .vendor_id = 0x004C,
    .product_id = 0x0320,
    .version = 0x0314,
    .device_name = BLE_HID_DEVICE_NAME,
    .manufacturer_name = "Apple Inc.",
    .serial_number = "ESP32-BLE-HID",
    .report_maps = report_maps,
    .report_maps_len = 1,
};

/* PnP ID 特征值（7 字节）：source=0x01(Bluetooth SIG), VID 0x004C, PID 0x0320, v0x0314 */
static const uint8_t bluetooth_pnp_id[BLE_HID_PNP_ID_LEN] = {
    0x01, 0x4C, 0x00, 0x20, 0x03, 0x14, 0x03,
};

/* ---- 广播 ---- */
/* 128 位形式的 HID 服务 UUID（标准 0x1812 的 128 位基础扩展） */
static uint8_t hid_service_uuid128[] = {
    0xFB, 0x34, 0x9B, 0x5F, 0x80, 0x00, 0x00, 0x80,
    0x00, 0x10, 0x00, 0x00, 0x12, 0x18, 0x00, 0x00,
};

static esp_ble_adv_data_t adv_data = {
    .set_scan_rsp = false,
    .include_name = false,
    .include_txpower = false,
    .min_interval = 0x0006,
    .max_interval = 0x0010,
    .appearance = ESP_HID_APPEARANCE_KEYBOARD,
    .manufacturer_len = 0,
    .p_manufacturer_data = NULL,
    .service_data_len = 0,
    .p_service_data = NULL,
    .service_uuid_len = sizeof(hid_service_uuid128),
    .p_service_uuid = hid_service_uuid128,
    .flag = (ESP_BLE_ADV_FLAG_GEN_DISC | ESP_BLE_ADV_FLAG_BREDR_NOT_SPT),
};

static esp_ble_adv_data_t scan_rsp_data = {
    .set_scan_rsp = true,
    .include_name = true,
    .include_txpower = false,
    .min_interval = 0,
    .max_interval = 0,
    .appearance = 0,
    .manufacturer_len = 0,
    .p_manufacturer_data = NULL,
    .service_data_len = 0,
    .p_service_data = NULL,
    .service_uuid_len = 0,
    .p_service_uuid = NULL,
    .flag = 0,
};

static esp_ble_adv_params_t adv_params = {
    .adv_int_min = 0x20,
    .adv_int_max = 0x30,
    .adv_type = ADV_TYPE_IND,
    .own_addr_type = BLE_ADDR_TYPE_PUBLIC,
    .channel_map = ADV_CHNL_ALL,
    .adv_filter_policy = ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY,
};

/* 汇总所有就绪条件，尝试开启 BLE 广播 */
static void maybe_start_advertising(void)
{
    bool can_start;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    can_start = s_slot_selected && s_profile_started && s_adv_data_ready && s_scan_rsp_ready &&
                s_identity_ready && !s_connected && !s_adv_starting &&
                !s_advertising && s_radio_owned && !s_identity_requested && !s_adv_stopping;
    if (can_start) {
        s_adv_starting = true;
    }
    xSemaphoreGive(s_lock);

    if (!can_start) {
        return;
    }

    esp_err_t err = esp_ble_gap_start_advertising(&adv_params);
    if (err != ESP_OK) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_adv_starting = false;
        xSemaphoreGive(s_lock);
        ESP_LOGE(TAG, "start advertising failed: %s", esp_err_to_name(err));
    }
}

/*
 * 更新设备名并重新配置 scan response，使名字带槽位序号（如 -1/-2/-3）生效。
 * 名字在 scan response 里（广播包 31 字节放不下），改完必须重新 config 才随包发出；
 * 先把 s_scan_rsp_ready 置 false，靠 SCAN_RSP_DATA_SET_COMPLETE_EVT 重新评估广播，
 * 避免旧名字的包在新名字就绪前被广播出去。
 */
static void apply_slot_device_name(uint8_t slot)
{
    char name[48];
    snprintf(name, sizeof(name), "%s-%u", BLE_HID_DEVICE_NAME, slot + 1);

    esp_err_t err = esp_ble_gap_set_device_name(name);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "set device name failed: %s", esp_err_to_name(err));
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_scan_rsp_ready = false;
    xSemaphoreGive(s_lock);
    err = esp_ble_gap_config_adv_data(&scan_rsp_data);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "reconfig scan rsp failed: %s", esp_err_to_name(err));
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_scan_rsp_ready = true;
        xSemaphoreGive(s_lock);
    }
    ESP_LOGI(TAG, "Device name set to %s", name);
}

/*
 * 切换本机 BLE 身份到指定槽位：
 *   - 槽 0：公共地址（PUBLIC）
 *   - 槽 1/2：以芯片基础 MAC 确定性派生的静态随机地址（RANDOM）
 * 随机地址：最高 2 位置为 11b（静态地址规范），最低字节与 (0x40+槽位) 异或，
 * 三个槽位是三个物理隔离的键盘，旧 Mac 不会抢连其它槽位。
 */
static void do_identity_switch(uint8_t slot)
{
    esp_bd_addr_t random_address;

    /*
     * 关键顺序：先把广播资格置为"未就绪"，再停止广播。
     * 名字在 scan response 里（apply_slot_device_name 异步重配），随机身份靠
     * SET_STATIC_RAND_ADDR_EVT 才就绪。若先停广播，ADV_STOP 完成事件可能在新
     * scan response 就绪前就触发 maybe_start_advertising，用上一槽位的旧 scan
     * response 把广播开起来——表现为扫描时看到的还是旧槽位名字。
     */
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_identity_ready = false;
    s_scan_rsp_ready = false;
    s_pending_identity = 0xFF;
    xSemaphoreGive(s_lock);

    /* 设备名带上槽位序号，并重配 scan response */
    apply_slot_device_name(slot);

    if (slot == 0) {
        adv_params.own_addr_type = BLE_ADDR_TYPE_PUBLIC;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_identity_ready = true;
        xSemaphoreGive(s_lock);
        ESP_LOGI(TAG, "Local identity: slot 0 (PUBLIC)");
        maybe_start_advertising();
        return;
    }

    const uint8_t *base = esp_bt_dev_get_address();
    if (base == NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_identity_ready = true;
        xSemaphoreGive(s_lock);
        ESP_LOGE(TAG, "get base MAC failed, keep current identity");
        maybe_start_advertising();
        return;
    }
    memcpy(random_address, base, ESP_BD_ADDR_LEN);
    random_address[0] = (random_address[0] & 0x3fU) | 0xc0U;
    random_address[5] ^= (uint8_t)(0x40U + slot);
    adv_params.own_addr_type = BLE_ADDR_TYPE_RANDOM;
    /* s_identity_ready 保持 false，等 SET_STATIC_RAND_ADDR_EVT 成功后再置 true */

    ESP_LOGI(TAG, "Local identity: slot %u (RANDOM %02x:%02x:%02x:%02x:%02x:%02x)",
             slot, random_address[0], random_address[1], random_address[2],
             random_address[3], random_address[4], random_address[5]);
    esp_err_t err = esp_ble_gap_set_rand_addr(random_address);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set rand addr failed: %s", esp_err_to_name(err));
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_identity_ready = true;
        xSemaphoreGive(s_lock);
        maybe_start_advertising();
    }
}

/* GAP callbacks never wait on an upstream discovery operation. A worker
 * pauses new central opens and waits for the active one to finish before
 * changing the advertising identity. Failed advertising is retried here. */
static void radio_maintenance_step(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool connected = s_connected;
    bool request = s_identity_requested;
    bool owned = s_radio_owned;
    bool need = s_slot_selected && !connected && (request || !s_advertising);
    bool disconnect = connected && request && !s_switch_disconnect_issued;
    if (disconnect) s_switch_disconnect_issued = true;
    xSemaphoreGive(s_lock);
    if (disconnect) { ble_hid_disconnect(); return; }
    if (!owned && need) {
        bridge_hid_radio_pause(true);
        if (!bridge_hid_radio_try_lock()) return;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_radio_owned = true;
        xSemaphoreGive(s_lock);
        owned = true;
    }
    if (!owned) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    connected = s_connected;
    request = s_identity_requested;
    bool advertising = s_advertising;
    bool starting = s_adv_starting;
    bool stopping = s_adv_stopping;
    uint8_t slot = s_requested_slot;
    xSemaphoreGive(s_lock);
    if (!connected && request) {
        if (starting || stopping) return;
        if (advertising) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            s_adv_stopping = true;
            xSemaphoreGive(s_lock);
            if (esp_ble_gap_stop_advertising() != ESP_OK) {
                xSemaphoreTake(s_lock, portMAX_DELAY);
                s_adv_stopping = false;
                xSemaphoreGive(s_lock);
            }
            return;
        }
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_identity_requested = false;
        xSemaphoreGive(s_lock);
        do_identity_switch(slot);
    }
    if (!connected) maybe_start_advertising();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool release = s_connected || (s_advertising && !s_identity_requested && !s_adv_stopping);
    bool resume = !s_identity_requested;
    if (release) s_radio_owned = false;
    xSemaphoreGive(s_lock);
    if (release) {
        bridge_hid_radio_unlock();
        if (resume) bridge_hid_radio_pause(false);
    }
}
static void link_health_step(uint32_t now)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool connected = s_connected && !s_input_suspended && !s_identity_requested;
    bool init_stalled = connected && !s_input_ready &&
        (s_authenticated ? (uint32_t)(now-s_authenticated_ms) >= 5000u :
                           (uint32_t)(now-s_connected_ms) >= 10000u);
    bool tx_stalled = connected && s_input_ready && s_error_window >= 8 &&
        (uint32_t)(now-s_first_error_ms) >= 1500 && (uint32_t)(now-s_last_error_ms) < 1000;
    if (s_input_ready && s_error_window && (uint32_t)(now-s_last_error_ms) >= 1000 &&
        (int32_t)(s_last_success_ms-s_last_error_ms) > 0) s_error_window=0;
    if (s_input_ready && (uint32_t)(now-s_connected_ms) >= 30000 && !s_error_window)
        s_recovery_streak=0;
    bool recover = (init_stalled || tx_stalled) && s_recovery_streak < 3;
    if (recover) {
        s_recovery_streak++; s_auto_recoveries++;
        s_input_ready=false; s_input_suspended=true;
        s_input_generation++;
        if (s_input_queue) xQueueReset(s_input_queue);
    }
    xSemaphoreGive(s_lock);
    if (recover) {
        ESP_LOGW(TAG, "Recovering current Mac link: %s (attempt %u/3)",
                 init_stalled ? "HID setup did not complete" : "persistent input send failure", s_recovery_streak);
        ble_hid_disconnect();
    }
}
static void radio_task(void *arg)
{
    (void)arg;
    for (;;) {
        link_health_step(link_now_ms());
        radio_maintenance_step();
        vTaskDelay(pdMS_TO_TICKS(250));
    }
}

/*
 * 切换到指定槽位：断开当前连接 → 换成本槽位的 BLE 身份。
 * 连接断开后（或本就没连接）才真正换身份，避免旧身份下改地址出错。
 */
esp_err_t ble_hid_switch_slot(uint8_t slot)
{
    if (s_lock == NULL || slot >= 3) {
        return ESP_ERR_INVALID_ARG;
    }

    bool connected;
    bool release;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    connected = s_connected;
    release = s_connected && s_authenticated && s_input_ready && s_hid_dev != NULL;
    s_input_suspended = true;
    s_input_ready = false;
    s_recovery_streak = 0;
    s_input_generation++;
    if (s_input_queue) xQueueReset(s_input_queue);
    s_slot_selected = true;
    s_switch_disconnect_issued = connected;
    s_pending_identity = slot;
    s_requested_slot = slot;
    s_identity_requested = true;
    s_identity_ready = false;
    s_scan_rsp_ready = false;
    bridge_hid_radio_pause(true);
    xSemaphoreGive(s_lock);

    /* Stop accepting new input, then release keys/buttons on the old Mac.
     * New input resumes only after the selected Mac authenticates. */
    if (release) {
        uint8_t keys[BLE_HID_KEYBOARD_REPORT_LEN] = {0};
        uint8_t pointer[7] = {0};
        transmit_input(1, keys, sizeof(keys), true);
        transmit_input(2, pointer, sizeof(pointer), true);
    }

    ESP_LOGI(TAG, "Switching to slot %u", slot);
    if (connected) {
        ble_hid_disconnect(); /* DISCONNECT 事件里会执行身份切换 */
    }
    return ESP_OK;
}

/*
 * 把 PnP ID 的来源字节从 esp_hidd 默认的 USB(0x02) 改写为 Bluetooth SIG(0x01)。
 * macOS 对 USB 来源与 Bluetooth SIG 来源的键盘处理路径不同，只有 Bluetooth SIG
 * 来源才会加载原生 AppleHIDKeyboardEventDriverV2（AppleVendorSupported=Yes、
 * SupportsGlobeKey=Yes）。在 GATT 属性表创建完成事件里动态改写。
 */
static void rewrite_pnp_id_source(const esp_ble_gatts_cb_param_t *param)
{
    if (param->add_attr_tab.status != ESP_GATT_OK ||
            param->add_attr_tab.svc_uuid.len != ESP_UUID_LEN_16 ||
            param->add_attr_tab.svc_uuid.uuid.uuid16 != ESP_GATT_UUID_DEVICE_INFO_SVC) {
        return;
    }
    for (uint16_t i = 0; i < param->add_attr_tab.num_handle; ++i) {
        uint16_t length = 0;
        const uint8_t *value = NULL;
        esp_gatt_status_t status = esp_ble_gatts_get_attr_value(
            param->add_attr_tab.handles[i], &length, &value);
        if (status != ESP_GATT_OK || length != BLE_HID_PNP_ID_LEN ||
                value == NULL ||
                memcmp(&value[1], &bluetooth_pnp_id[1], BLE_HID_PNP_ID_LEN - 1) != 0) {
            continue;
        }
        esp_ble_gatts_set_attr_value(param->add_attr_tab.handles[i],
                                     BLE_HID_PNP_ID_LEN,
                                     (uint8_t *)bluetooth_pnp_id);
        ESP_LOGI(TAG, "PnP ID rewritten to Bluetooth SIG source (Apple VID/PID)");
        break;
    }
}

/*
 * BLE 连接参数更新任务：
 * 连上后等待 1.5 秒（避开 SMP 配对加密与 GATT 服务发现冲突），向 Mac 申请连接参数：
 * - 连接间隔: 15.00ms ~ 30.00ms
 * - 延迟: 2
 * - 监督超时: 6000ms (6.0s)
 * 相较 Apple 原生键盘的 11.25ms 紧凑间隔，这里放宽到 15~30ms 并允许跳过 2 个
 * 连接事件，把 BLE 射频占空比降下来，给「经典蓝牙(连键盘)+BLE(连Mac)+WiFi STA」
 * 三路共存的射频调度留足余量，避免 Mac 因链路层响应超时(0x22 LMP Response
 * Timeout)而断连。6 秒监督超时进一步抵御偶发丢包。
 */
static void conn_param_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1500));

    esp_ble_conn_update_params_t conn_params;
    memset(&conn_params, 0, sizeof(conn_params));

    bool connected = false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    connected = s_connected;
    if (connected) {
        memcpy(conn_params.bda, s_conn_raw_bda, ESP_BD_ADDR_LEN);
    }
    xSemaphoreGive(s_lock);

    if (connected) {
        conn_params.min_int = 0x000C; /* 12 * 1.25ms = 15.00ms */
        conn_params.max_int = 0x0018; /* 24 * 1.25ms = 30.00ms */
        conn_params.latency = 2;      /* 允许跳过最多 2 个连接事件，降低射频占空比 */
        conn_params.timeout = 600;    /* 600 * 10ms = 6000ms (6.0s) */

        esp_err_t err = esp_ble_gap_update_conn_params(&conn_params);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Request conn params update failed: %s",
                     esp_err_to_name(err));
        } else {
            ESP_LOGI(TAG, "Requested conn params: interval 15-30ms, latency 2, timeout 6000ms");
        }
    }

    vTaskDelete(NULL);
}

/*
 * 捕获 Battery Service 的电量特征值句柄。
 * esp_hidd 创建 Battery Service（0x180F）时固定生成 5 个属性：
 *   0: Primary Service, 1: Battery Level 特征声明, 2: Battery Level 特征值,
 *   3: CCC, 4: Presentation Format。
 * 电量特征值（index 2，UUID 0x2A19）的句柄后续要用来显式写回真实电量。
 */
static void capture_battery_level_handle(const esp_ble_gatts_cb_param_t *param)
{
    if (param->add_attr_tab.status != ESP_GATT_OK ||
            param->add_attr_tab.svc_uuid.len != ESP_UUID_LEN_16 ||
            param->add_attr_tab.svc_uuid.uuid.uuid16 != ESP_GATT_UUID_BATTERY_SERVICE_SVC) {
        return;
    }
    if (param->add_attr_tab.num_handle < 3 || param->add_attr_tab.handles == NULL) {
        return;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_battery_level_handle = param->add_attr_tab.handles[2];
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "Battery Level attribute handle captured: %u",
             (unsigned)s_battery_level_handle);
}

static void capture_hid_input_handles(const esp_ble_gatts_cb_param_t *param)
{
#ifdef ESP_PLATFORM
    if (param->add_attr_tab.status != ESP_GATT_OK ||
        param->add_attr_tab.svc_uuid.len != ESP_UUID_LEN_16 ||
        param->add_attr_tab.svc_uuid.uuid.uuid16 != ESP_GATT_UUID_HID_SVC) return;
    uint16_t *handles=param->add_attr_tab.handles;
    if (!handles) return;
    for (unsigned i=3; i<param->add_attr_tab.num_handle; i++) {
        const uint8_t *ref=NULL, *ccc=NULL; uint16_t nr=0, nc=0;
        if (esp_ble_gatts_get_attr_value(handles[i], &nr, &ref) != ESP_GATT_OK ||
            nr != 2 || !ref || ref[1] != 1 || ref[0] < 1 || ref[0] > 2) continue;
        /* Our SDK-built HID table places each input Report Reference directly
         * after its CCC. Characteristic declarations cannot be read through
         * get_attr_value, so identify our two unique input references here. */
        if (esp_ble_gatts_get_attr_value(handles[i-1], &nc, &ccc) != ESP_GATT_OK ||
            (nc != 0 && nc != 2)) continue;
        s_input_ccc[ref[0]]=handles[i-1];
        ESP_LOGI(TAG,"HID input report %u CCC handle=%u",ref[0],handles[i-1]);
    }
#else
    (void)param;
#endif
}

/* GATTS 事件回调：转发给 esp_hidd，顺带改写 PnP 来源、执行活动目标策略 */
static void gatts_cb(esp_gatts_cb_event_t event, esp_gatt_if_t gatts_if,
                     esp_ble_gatts_cb_param_t *param)
{
#ifdef ESP_PLATFORM
    /* GATTS also sees physical links initiated by our GATT client. Those
     * keyboards are upstream, not Macs connected to the HID server. */
    if (event == ESP_GATTS_CONNECT_EVT && param->connect.link_role == 0) return;
    if (event == ESP_GATTS_DISCONNECT_EVT &&
            memcmp(param->disconnect.remote_bda, s_conn_raw_bda, ESP_BD_ADDR_LEN) != 0) return;
#endif
    if (event == ESP_GATTS_CREAT_ATTR_TAB_EVT) {
        rewrite_pnp_id_source(param);
        capture_battery_level_handle(param);
        capture_hid_input_handles(param);
    }

    if (event == ESP_GATTS_CONNECT_EVT) {
        char bda[18];
        bda_to_str(param->connect.remote_bda, bda, sizeof(bda));

        xSemaphoreTake(s_lock, portMAX_DELAY);
        bool fresh = !s_conn_bda[0] || s_conn_id != param->connect.conn_id ||
                     memcmp(s_conn_raw_bda,param->connect.remote_bda,6);
        s_transport_seen=true;
        if (fresh) {
            reset_hid_readiness_locked();
            s_input_generation++;
            if (s_input_queue) xQueueReset(s_input_queue);
        }
        s_gatts_if = gatts_if;
        s_conn_id = param->connect.conn_id;
        memcpy(s_conn_raw_bda, param->connect.remote_bda, ESP_BD_ADDR_LEN);
        snprintf(s_conn_bda, sizeof(s_conn_bda), "%s", bda);
        xSemaphoreGive(s_lock);

        ESP_LOGI(TAG, "BLE peer connected: %s", bda);
    } else if (event == ESP_GATTS_DISCONNECT_EVT) {
        uint16_t reason = (uint16_t)param->disconnect.reason;
        const char *desc = gatt_disconnect_reason_str(reason);
        bool was_connected = false;

        xSemaphoreTake(s_lock, portMAX_DELAY);
        was_connected = (s_conn_bda[0] != '\0');
        s_conn_bda[0] = '\0';
        s_input_ready=false;
        s_last_disconnect_reason = reason;
        if (reason != 0) {
            snprintf(s_last_disconnect_reason_str, sizeof(s_last_disconnect_reason_str),
                     "0x%02x (%s)", reason, desc);
        }
        xSemaphoreGive(s_lock);

        if (was_connected) {
            ESP_LOGW(TAG, "BLE peer disconnected, reason=0x%02x (%s)", reason, desc);
        }
    }

    if (event == ESP_GATTS_WRITE_EVT && param->write.conn_id == s_conn_id && !param->write.is_prep &&
        param->write.len == 2) {
        for (unsigned id=1;id<=2;id++) if (s_input_ccc[id] && param->write.handle == s_input_ccc[id]) {
            bool enabled=(param->write.value[0]&3)!=0;
            xSemaphoreTake(s_lock,portMAX_DELAY);
            if (enabled) s_subscription_mask |= 1u << (id-1);
            else { s_subscription_mask &= ~(1u << (id-1)); s_input_ready=false; s_hid_configured=false; }
            if (s_subscription_mask == 3) s_hid_configured=true;
            xSemaphoreGive(s_lock);
            ESP_LOGI(TAG,"HID subscription conn=%u report=%u enabled=%d",param->write.conn_id,id,enabled);
        }
    }
    if (event == ESP_GATTS_CONF_EVT && param->conf.conn_id == s_conn_id && param->conf.status != ESP_GATT_OK) {
        xSemaphoreTake(s_lock,portMAX_DELAY);
        s_conf_errors++;
        if (!s_error_window) s_first_error_ms=link_now_ms();
        s_error_window++; s_last_error_ms=link_now_ms();
        xSemaphoreGive(s_lock);
        ESP_LOGW(TAG,"Input completion error conn=%u status=0x%02x",param->conf.conn_id,param->conf.status);
    }
    if (event == ESP_GATTS_CONGEST_EVT && param->congest.conn_id == s_conn_id) {
        xSemaphoreTake(s_lock,portMAX_DELAY);
        s_congested=param->congest.congested;
        xSemaphoreGive(s_lock);
        ESP_LOGI(TAG,"Mac input congestion=%d",param->congest.congested);
    }
    esp_hidd_gatts_event_handler(event, gatts_if, param);
    if (event == ESP_GATTS_WRITE_EVT) {
        xSemaphoreTake(s_lock,portMAX_DELAY);
        update_hid_readiness_locked();
        xSemaphoreGive(s_lock);
    }
}

/* BLE GAP 事件回调：广播就绪与安全配对 */
static void ble_gap_cb(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param)
{
#ifdef ESP_PLATFORM
    bridge_ble_scan_event(event, param);
    if (bt_conn_handle_ble_gap_event(event, param)) return;
#endif
    switch (event) {
    case ESP_GAP_BLE_ADV_DATA_SET_COMPLETE_EVT:
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_adv_data_ready = param->adv_data_cmpl.status == ESP_BT_STATUS_SUCCESS;
        xSemaphoreGive(s_lock);
        ESP_LOGI(TAG, "adv data configured, status=0x%02x",
                 param->adv_data_cmpl.status);
        maybe_start_advertising();
        break;

    case ESP_GAP_BLE_SCAN_RSP_DATA_SET_COMPLETE_EVT:
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_scan_rsp_ready = param->scan_rsp_data_cmpl.status == ESP_BT_STATUS_SUCCESS;
        xSemaphoreGive(s_lock);
        ESP_LOGI(TAG, "scan rsp configured, status=0x%02x",
                 param->scan_rsp_data_cmpl.status);
        maybe_start_advertising();
        break;

    case ESP_GAP_BLE_ADV_START_COMPLETE_EVT:
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_adv_starting = false;
        s_advertising = param->adv_start_cmpl.status == ESP_BT_STATUS_SUCCESS;
        xSemaphoreGive(s_lock);
        ESP_LOGI(TAG, "Advertising %s", s_advertising ? "started" : "start failed");
        break;

    case ESP_GAP_BLE_ADV_STOP_COMPLETE_EVT:
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_adv_starting = false;
        s_advertising = false;
        s_adv_stopping = false;
        xSemaphoreGive(s_lock);
        /* 停止可能是为了切换身份，重新评估是否开广播 */
        maybe_start_advertising();
        break;

    case ESP_GAP_BLE_SET_STATIC_RAND_ADDR_EVT:
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_identity_ready = param->set_rand_addr_cmpl.status == ESP_BT_STATUS_SUCCESS;
        if (!s_identity_ready) s_identity_requested = true;
        xSemaphoreGive(s_lock);
        ESP_LOGI(TAG, "Static rand addr set, status=0x%02x",
                 param->set_rand_addr_cmpl.status);
        maybe_start_advertising();
        break;

    case ESP_GAP_BLE_UPDATE_CONN_PARAMS_EVT:
        ESP_LOGI(TAG, "Conn params updated: status=0x%02x, int=%.2fms, latency=%u, timeout=%ums",
                 param->update_conn_params.status,
                 param->update_conn_params.conn_int * 1.25f,
                 (unsigned)param->update_conn_params.latency,
                 (unsigned)param->update_conn_params.timeout * 10);
        break;

    case ESP_GAP_BLE_SEC_REQ_EVT: {
        /* Mac 请求加密/配对：自动接受，协议栈利用保存的 IRK/LTK 解析与加密 */
        char bda[18];
        bda_to_str(param->ble_security.ble_req.bd_addr, bda, sizeof(bda));
        ESP_LOGI(TAG, "Security request from %s: auto-accept", bda);
        esp_ble_gap_security_rsp(param->ble_security.ble_req.bd_addr, true);
        break;
    }

    case ESP_GAP_BLE_NC_REQ_EVT: {
        /* Numeric Comparison 数字比对：自动确认 */
        char bda[18];
        bda_to_str(param->ble_security.key_notif.bd_addr, bda, sizeof(bda));
        ESP_LOGI(TAG, "Numeric comparison from %s (%06u): auto-accept", bda,
                 (unsigned)param->ble_security.key_notif.passkey);
        esp_ble_confirm_reply(param->ble_security.key_notif.bd_addr, true);
        break;
    }

    case ESP_GAP_BLE_PASSKEY_NOTIF_EVT:
        ESP_LOGI(TAG, "Passkey notify: %06u",
                 (unsigned)param->ble_security.key_notif.passkey);
        break;

    case ESP_GAP_BLE_AUTH_CMPL_EVT:
        if (param->ble_security.auth_cmpl.success) {
            char bda[18];
            bda_to_str(param->ble_security.auth_cmpl.bd_addr, bda, sizeof(bda));
            xSemaphoreTake(s_lock, portMAX_DELAY);
            s_authenticated = true;
            s_authenticated_ms = link_now_ms();
            s_input_suspended = s_identity_requested;
            update_hid_readiness_locked();
            ble_hid_peer_callback_t cb = s_peer_cb;
            xSemaphoreGive(s_lock);
            ESP_LOGI(TAG, "Pairing complete with %s, bond stored", bda);
            if (cb != NULL) {
                cb(bda, true);
            }
        } else {
            ESP_LOGW(TAG, "Pairing failed, reason: 0x%02x",
                     param->ble_security.auth_cmpl.fail_reason);
        }
        break;

    default:
        break;
    }
}

/* esp_hidd 事件回调 */
static void hidd_cb(void *handler_args, esp_event_base_t base, int32_t id,
                    void *event_data)
{
    (void)handler_args;
    (void)base;
    esp_hidd_event_t event = (esp_hidd_event_t)id;
    esp_hidd_event_data_t *param = event_data;

    switch (event) {
    case ESP_HIDD_START_EVENT:
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_profile_started = true;
        xSemaphoreGive(s_lock);
        ESP_LOGI(TAG, "HID profile started");
        maybe_start_advertising();
        break;

    case ESP_HIDD_CONNECT_EVENT:
        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (!s_transport_seen) reset_hid_readiness_locked();
        s_connected = true;
        update_hid_readiness_locked();
        s_advertising = false;
        /* Bonded Macs can finish GAP authentication before the HID event
         * task receives CONNECT. DISCONNECT already clears authentication;
         * do not overwrite a successful fast-reconnect authentication here. */
        xSemaphoreGive(s_lock);
        ESP_LOGI(TAG, "Mac connected");
        if (xTaskCreate(conn_param_task, "ble_conn_prm", 2048, NULL, 5, NULL) != pdPASS) {
            ESP_LOGW(TAG, "Create conn param task failed");
        }
        break;

    case ESP_HIDD_PROTOCOL_MODE_EVENT:
        ESP_LOGI(TAG, "Protocol mode set: %s",
                 esp_hid_protocol_mode_str(param->protocol_mode.protocol_mode));
        break;

    case ESP_HIDD_OUTPUT_EVENT:
        /* Mac 下发 Output 报告（如 Caps Lock 状态）：解析 LED 掩码并回调，
         * 由上层转发给上游 Magic Keyboard 写回实体指示灯 */
        {
            uint8_t leds = 0;
            bool decoded = keyboard_led_report_decode(param->output.report_id,
                                                      param->output.data,
                                                      param->output.length,
                                                      &leds);
            ble_hid_keyboard_led_callback_t cb = NULL;
            void *ctx = NULL;
            if (decoded) {
                xSemaphoreTake(s_lock, portMAX_DELAY);
                s_keyboard_leds = leds;
                s_hid_configured = true;
                update_hid_readiness_locked();
                cb = s_led_cb;
                ctx = s_led_cb_ctx;
                xSemaphoreGive(s_lock);
            }
            {
                char hex[64] = "";
                size_t n = param->output.length;
                if (n > 31) {
                    n = 31;
                }
                for (size_t i = 0; i < n; i++) {
                    size_t o = strlen(hex);
                    snprintf(hex + o, sizeof(hex) - o, "%02x ", param->output.data[i]);
                }
                ESP_LOGI(TAG, "Output report (rid=%u): %s parsed=%u leds=0x%02x",
                         param->output.report_id, hex, decoded, leds);
            }
            if (decoded && cb != NULL) {
                cb(leds, ctx);
            }
        }
        break;

    case ESP_HIDD_DISCONNECT_EVENT:
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_connected = false;
        s_switch_disconnect_issued = false;
        s_authenticated = false;
        reset_hid_readiness_locked();
        s_input_generation++;
        if (s_input_queue) xQueueReset(s_input_queue);
        s_keyboard_leds = 0;
        uint8_t pending = s_pending_identity;
        ble_hid_keyboard_led_callback_t cb = s_led_cb;
        void *ctx = s_led_cb_ctx;
        xSemaphoreGive(s_lock);
        /* Mac 断开：清掉上游键盘的指示灯（Caps Lock 复位） */
        if (cb != NULL) {
            cb(0, ctx);
        }
        ESP_LOGI(TAG, "Mac disconnected");
        if (pending != 0xFF) {
            /* 切换槽位时挂了待切身份：现在连接已断，安全地换身份 */
            /* The maintenance worker applies the queued identity. */
        } else {
            maybe_start_advertising();
        }
        break;

    default:
        break;
    }
}

/*
 * 把一帧 11 字节键盘报告通过 GATT Notify 发给当前连接的 Mac。
 * 调用方：esp_hidh 事件任务（bt_conn 的 HID INPUT 回调转发过来）。
 * 只在已连接且已认证时发送，否则静默丢弃。
 */
static esp_err_t transmit_input_generation(uint8_t id, const uint8_t *report, size_t length, bool releasing, uint32_t generation)
{
    if (!report || !s_hid_dev || !s_lock || !s_tx_lock) return ESP_ERR_INVALID_STATE;
    /* esp_hidd uses one completion semaphore for all input reports. Serialize
     * keyboard, pointer and switch-release writes, and recheck the switch gate
     * after taking the transmit lock so queued old input cannot follow release. */
    xSemaphoreTake(s_tx_lock, portMAX_DELAY);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool can_send = s_connected && s_authenticated && (s_input_ready || releasing) && (!s_input_suspended || releasing) &&
                    (releasing || generation == s_input_generation);
    s_tx_busy = can_send;
    xSemaphoreGive(s_lock);
    esp_err_t ret = can_send ? esp_hidd_dev_input_set(s_hid_dev, 0, id, (uint8_t *)report, length)
                            : ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_tx_busy = false;
    if (ret == ESP_OK) { s_tx_sent++; s_last_success_ms=link_now_ms(); }
    else if (can_send) {
        s_tx_errors++;
        if (!s_error_window) s_first_error_ms=link_now_ms();
        s_error_window++; s_last_error_ms=link_now_ms();
    }
    xSemaphoreGive(s_lock);
    xSemaphoreGive(s_tx_lock);
    return ret;
}

static esp_err_t transmit_input(uint8_t id, const uint8_t *report, size_t length, bool releasing)
{
    return transmit_input_generation(id, report, length, releasing, s_input_generation);
}

/* Never wait for GATTS completion on the HID host event loop. A busy mouse
 * can fill that loop's queue while BTC is posting notifications, otherwise
 * preventing BTC from processing the completion we are waiting for. */
static bool enqueue_input(uint8_t id, const uint8_t *data, size_t length)
{
    if (!data || !s_input_queue || length > 11) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool accepted = s_connected && s_authenticated && s_input_ready && !s_input_suspended;
    if (accepted) {
        input_frame_t frame = {.generation=s_input_generation, .id=id, .length=length};
        memcpy(frame.data, data, length);
        if (xQueueSend(s_input_queue, &frame, 0) != pdTRUE) {
            /* Overload must not strand a key/button release behind motion.
             * Invalidate the backlog and recover with both devices released. */
            s_queue_overflows++;
            s_input_generation++;
            xQueueReset(s_input_queue);
            input_frame_t release = {.generation=s_input_generation, .id=1, .length=11};
            xQueueSend(s_input_queue, &release, 0);
            release.id=2; release.length=7;
            xQueueSend(s_input_queue, &release, 0);
            frame.generation=s_input_generation;
            xQueueSend(s_input_queue, &frame, 0);
        }
    }
    xSemaphoreGive(s_lock);
    return accepted;
}

/* Coalesce queued motion only when buttons and connection generation match.
 * Keyboard frames and button transitions remain ordered barriers. */
static input_frame_t s_pending_input;
static bool s_have_pending_input;
static int32_t signed_axis(const uint8_t *data)
{
    uint16_t raw = data[0] | ((uint16_t)data[1] << 8);
    return raw < 32768 ? raw : (int32_t)raw-65536;
}
static void merge_axis(uint8_t *out, const uint8_t *next)
{
    int32_t value = signed_axis(out) + signed_axis(next);
    if (value < -32767) value = -32767;
    if (value > 32767) value = 32767;
    uint16_t raw = (uint16_t)value;
    out[0] = raw; out[1] = raw >> 8;
}
static bool input_pump(TickType_t timeout)
{
    input_frame_t frame;
    if (s_have_pending_input) {
        frame = s_pending_input; s_have_pending_input = false;
    } else if (xQueueReceive(s_input_queue, &frame, timeout) != pdTRUE) return false;
    if (frame.id == 2 && frame.length == 7) {
        input_frame_t next;
        for (unsigned n=0; n<INPUT_QUEUE_LENGTH &&
             xQueueReceive(s_input_queue, &next, 0) == pdTRUE; n++) {
            if (next.id != 2 || next.length != 7 || next.generation != frame.generation ||
                next.data[0] != frame.data[0]) {
                s_pending_input = next; s_have_pending_input = true; break;
            }
            merge_axis(frame.data+1, next.data+1);
            merge_axis(frame.data+3, next.data+3);
            for (unsigned i=5;i<7;i++) {
                int value = (int8_t)frame.data[i] + (int8_t)next.data[i];
                frame.data[i] = value < -127 ? (uint8_t)-127 : value > 127 ? 127 : (uint8_t)value;
            }
        }
    }
    /* ESP_FAIL includes transient L2CAP congestion. Retry with a short yield
     * instead of dropping a release; every attempt rechecks the active Mac. */
    for (unsigned retry=0; retry<4; retry++) {
        esp_err_t ret = transmit_input_generation(frame.id, frame.data, frame.length, false, frame.generation);
        if (ret != ESP_FAIL) break;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return true;
}
static void input_task(void *arg)
{
    (void)arg;
    for (;;) input_pump(portMAX_DELAY);
}
void ble_hid_keyboard_report(const uint8_t report[BLE_HID_KEYBOARD_REPORT_LEN])
{
    enqueue_input(1, report, BLE_HID_KEYBOARD_REPORT_LEN);
}
bool ble_hid_pointer_report(const uint8_t report[7])
{
    return enqueue_input(2, report, 7);
}

/* 初始化 BLE HID 键盘外设（必须在 Bluedroid 启用之后调用） */
esp_err_t ble_hid_init(void)
{
    if (bridge_hid_open_init() != ESP_OK) return ESP_ERR_NO_MEM;
    if (s_tx_lock == NULL) {
        s_tx_lock = xSemaphoreCreateMutex();
        if (s_tx_lock == NULL) return ESP_ERR_NO_MEM;
    }
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
        if (s_lock == NULL) {
            ESP_LOGE(TAG, "Create lock failed");
            return ESP_ERR_NO_MEM;
        }
    }

    if (!s_input_queue) {
        s_input_queue = xQueueCreate(INPUT_QUEUE_LENGTH, sizeof(input_frame_t));
        if (!s_input_queue || xTaskCreate(input_task, "hid_input_tx", 3072, NULL, 5, NULL) != pdPASS)
            return ESP_ERR_NO_MEM;
    }

    if (xTaskCreate(radio_task, "ble_radio", 4096, NULL, 5, NULL) != pdPASS)
        return ESP_ERR_NO_MEM;

    /* 电量异步写入队列必须早于蓝牙回调创建，保证连接后事件到达时可用 */
    if (s_battery_queue == NULL) {
        s_battery_queue = xQueueCreate(BLE_HID_BATTERY_QUEUE_LEN,
                                       sizeof(uint8_t));
        if (s_battery_queue == NULL) {
            ESP_LOGE(TAG, "Create battery queue failed");
            return ESP_ERR_NO_MEM;
        }
    }

    /* 注册 GAP / GATTS 回调 */
    esp_err_t ret = esp_ble_gap_register_callback(ble_gap_cb);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "gap callback register failed: %s", esp_err_to_name(ret));
        return ret;
    }
    ret = esp_ble_gatts_register_callback(gatts_cb);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "gatts callback register failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* ---- SMP 安全参数：Secure Connections + MITM + Bonding ---- */
    esp_ble_auth_req_t auth = ESP_LE_AUTH_REQ_SC_MITM_BOND;
    ret = esp_ble_gap_set_security_param(ESP_BLE_SM_AUTHEN_REQ_MODE, &auth, sizeof(auth));
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "set authen req failed: %s", esp_err_to_name(ret));
    }
    esp_ble_io_cap_t io_cap = ESP_IO_CAP_IO;
    ret = esp_ble_gap_set_security_param(ESP_BLE_SM_IOCAP_MODE, &io_cap, sizeof(io_cap));
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "set io cap failed: %s", esp_err_to_name(ret));
    }
    uint8_t init_key = ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK;
    ret = esp_ble_gap_set_security_param(ESP_BLE_SM_SET_INIT_KEY, &init_key, sizeof(init_key));
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "set init key failed: %s", esp_err_to_name(ret));
    }
    uint8_t rsp_key = ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK;
    ret = esp_ble_gap_set_security_param(ESP_BLE_SM_SET_RSP_KEY, &rsp_key, sizeof(rsp_key));
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "set rsp key failed: %s", esp_err_to_name(ret));
    }
    uint8_t key_size = 16;
    ret = esp_ble_gap_set_security_param(ESP_BLE_SM_MAX_KEY_SIZE, &key_size, sizeof(key_size));
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "set max key size failed: %s", esp_err_to_name(ret));
    }

    /* 广播设备名与广播/扫描响应数据 */
    ret = esp_ble_gap_set_device_name(BLE_HID_DEVICE_NAME);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "set device name failed: %s", esp_err_to_name(ret));
    }
    ret = esp_ble_gap_config_adv_data(&adv_data);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "set adv data failed: %s", esp_err_to_name(ret));
        return ret;
    }
    ret = esp_ble_gap_config_adv_data(&scan_rsp_data);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "set scan rsp failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* 初始化 ESP-IDF HID Device 组件（BLE 传输） */
    ret = esp_hidd_dev_init(&device_config, ESP_HID_TRANSPORT_BLE,
                            hidd_cb, &s_hid_dev);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "esp_hidd_dev_init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* 初始电量 100%（还没拿到真实电量前的兜底值，拿到后立即被覆盖） */
    ret = esp_hidd_dev_battery_set(s_hid_dev, 100);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "battery set failed: %s", esp_err_to_name(ret));
    }

    /* 启动电量异步写入任务 */
    if (xTaskCreate(battery_task, "ble_battery", BLE_HID_BATTERY_TASK_STACK,
                    NULL, BLE_HID_BATTERY_TASK_PRIORITY, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Create battery task failed");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "BLE HID keyboard initialized");
    return ESP_OK;
}

/* 设置活动目标连接策略（保留接口兼容，多槽位物理隔离已由 ble_hid_switch_slot 处理） */
esp_err_t ble_hid_set_active_peer(const char *bda)
{
    if (s_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    snprintf(s_active_peer, sizeof(s_active_peer), "%s", bda ? bda : "");
    xSemaphoreGive(s_lock);

    ESP_LOGI(TAG, "Active peer set to %s", s_active_peer[0] ? s_active_peer : "(any)");
    return ESP_OK;
}

void ble_hid_get_connected_peer(char *bda_out, size_t len)
{
    if (bda_out == NULL || len == 0 || s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    snprintf(bda_out, len, "%s", s_conn_bda);
    xSemaphoreGive(s_lock);
}

esp_err_t ble_hid_disconnect(void)
{
    if (s_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    bool connected = false;
    esp_gatt_if_t gatts_if = ESP_GATT_IF_NONE;
    uint16_t conn_id = 0;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    connected = s_connected;
    gatts_if = s_gatts_if;
    conn_id = s_conn_id;
    xSemaphoreGive(s_lock);

    if (!connected || gatts_if == ESP_GATT_IF_NONE) {
        return ESP_OK; /* 本来就没连着 */
    }

    ESP_LOGI(TAG, "Forcing disconnect of current Mac");
    return esp_ble_gatts_close(gatts_if, conn_id);
}

bool ble_hid_is_connected(void)
{
    bool connected = false;
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        connected = s_connected;
        xSemaphoreGive(s_lock);
    }
    return connected;
}

void ble_hid_get_disconnect_info(uint16_t *reason_code, char *reason_str_out,
                                 size_t max_len)
{
    if (s_lock == NULL) {
        if (reason_code != NULL) *reason_code = 0;
        if (reason_str_out != NULL && max_len > 0) snprintf(reason_str_out, max_len, "none");
        return;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (reason_code != NULL) {
        *reason_code = s_last_disconnect_reason;
    }
    if (reason_str_out != NULL && max_len > 0) {
        snprintf(reason_str_out, max_len, "%s", s_last_disconnect_reason_str);
    }
    xSemaphoreGive(s_lock);
}

void ble_hid_reset_disconnect_info(void)
{
    if (s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_last_disconnect_reason = 0;
    snprintf(s_last_disconnect_reason_str, sizeof(s_last_disconnect_reason_str), "none");
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "Disconnect reason reset");
}

esp_err_t ble_hid_peer_callback_set(ble_hid_peer_callback_t callback)
{
    if (s_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_peer_cb = callback;
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

/* 把上游真实电量异步写入 BLE Battery Service */
esp_err_t ble_hid_battery_update(uint8_t level, uint8_t flags)
{
    if (s_lock == NULL || s_battery_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (level > 100) {
        return ESP_ERR_INVALID_ARG;
    }

    /* 电量是电平状态，队列只保留最新一份 */
    if (xQueueOverwrite(s_battery_queue, &level) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_battery_valid = true;
    s_battery_level = level;
    s_battery_flags = flags;
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

bool ble_hid_get_battery(uint8_t *level_out, uint8_t *flags_out)
{
    if (s_lock == NULL) {
        return false;
    }
    bool valid;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    valid = s_battery_valid;
    if (level_out != NULL) {
        *level_out = s_battery_level;
    }
    if (flags_out != NULL) {
        *flags_out = s_battery_flags;
    }
    xSemaphoreGive(s_lock);
    return valid;
}

esp_err_t ble_hid_keyboard_led_callback_set(ble_hid_keyboard_led_callback_t callback,
                                            void *context)
{
    if (s_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_led_cb = callback;
    s_led_cb_ctx = context;
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

void ble_hid_get_keyboard_leds(uint8_t *leds_out)
{
    if (leds_out == NULL || s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *leds_out = s_keyboard_leds;
    xSemaphoreGive(s_lock);
}

void ble_hid_log_status(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    ESP_LOGI(TAG, "LINK connected=%d authenticated=%d suspended=%d advertising=%d starting=%d identity_pending=%d radio_owned=%d tx_busy=%d sent=%" PRIu32 " errors=%" PRIu32 " overflows=%" PRIu32,
             s_connected, s_authenticated, s_input_suspended, s_advertising, s_adv_starting,
             s_identity_requested, s_radio_owned, s_tx_busy, s_tx_sent, s_tx_errors, s_queue_overflows);
    ESP_LOGI(TAG,"HID ready=%d configured=%d subscriptions=0x%02x ccc=%u/%u congested=%d conf_errors=%" PRIu32 " error_window=%" PRIu32 " auto_recoveries=%" PRIu32,
             s_input_ready,s_hid_configured,s_subscription_mask,s_input_ccc[1],s_input_ccc[2],s_congested,s_conf_errors,s_error_window,s_auto_recoveries);
    xSemaphoreGive(s_lock);
}
