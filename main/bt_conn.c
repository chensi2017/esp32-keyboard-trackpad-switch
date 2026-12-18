/* Modified 2026-12-17 for dual-input connections and synchronized BOOT switching. */
/*
 * bt_conn.c - 经典蓝牙设备连接模块的实现
 *
 * 用 ESP-IDF 自带的 Classic HID Host（esp_hidh，需要开启
 * CONFIG_BT_HID_HOST_ENABLED）连接 Magic Keyboard 这类 HID 键盘。
 * 相比手动 L2CAP，内置 HID Host 会自动完成整套流程：
 *   1. 发起 ACL 链路 + 触发配对（SSP / Legacy PIN）
 *   2. 通过 SDP 找到键盘的 HID 服务
 *   3. 建立 HID 控制通道 (PSM 0x11) 与中断通道 (PSM 0x13)
 *   4. 解析键盘上报的 HID 输入报告，通过事件回调交给我们
 *
 * 【连接/重连模型】
 * esp_hidh_dev_close() 是异步的：旧设备要等收到 CLOSE 事件后才真正从
 * HID Host 里注销。这期间立刻 esp_hidh_dev_open() 会报 "Already Connected"。
 * 所以这里用"目标地址 + CLOSE 事件驱动"的模型：
 *   - s_bda 是用户想要的连接目标；
 *   - 连接时若旧设备还在，先关闭它并把状态置为"连接中"；
 *   - 等 CLOSE 事件回来后，如果用户还想要连接，就自动重开目标设备。
 *
 * 配对相关的 GAP 事件（SSP 数字确认、PIN 请求、认证完成……）由 bt_scan
 * 的 GAP 回调转发给 bt_conn_gap_event()。为了安全，只会对"当前正在连接
 * 的设备"自动应答确认，其它设备的请求一律拒绝。
 *
 * 状态变量被两个任务访问——蓝牙/事件任务写、HTTP 任务读，用互斥锁保护。
 */

#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_bt.h"
#include "esp_gap_bt_api.h"
#include "esp_hidh.h"
#include "bt_conn.h"
#include "bt_scan.h"
#include "keyboard_report.h"
#include "pointer_report.h"
#ifdef ESP_PLATFORM
#include "esp_hidh_gattc.h"
#include "esp_gattc_api.h"
#include "trackpad_link.h"
#include "hid_open.h"
#include "battery_monitor.h"
#endif
#include "ble_hid.h"
#include "nvs_flash.h"
#include "nvs.h"

static const char *TAG = "bt_conn";

/* 页超时：对端没在这么多时间内回应就叫"页超时"（HCI 错误 0x04）。
 * 默认 0x2000（5.12s），这里调长一些，给休眠/唤醒中的键盘更多回应时间。 */
#define BT_CONN_PAGE_TIMEOUT 0x4000   /* 0.625ms * 0x4000 = 10.24s */

/* 连接失败后的自动重试：键盘可能正在休眠/唤醒，重试几次成功率更高 */
#define BT_CONN_MAX_RETRIES    3
#define BT_CONN_RETRY_DELAY_MS 2000

/* 上游自动重连：上电/意外断开后周期性尝试连接已保存的键盘 */
#define BT_CONN_AUTO_RETRY_MS  10000

/* A3203 键盘报告描述符中的键盘输入报告索引（第 0 张 Report Map） */
#define BT_CONN_KEYBOARD_REPORT_MAP 0
/* A3203 键盘输入报告 ID */
#define BT_CONN_KEYBOARD_REPORT_ID 1
/* A3203 电池电量报告 ID (0x90)，载荷 2 字节：Byte0=标志位，Byte1=百分比 */
#define BT_CONN_BATTERY_REPORT_ID 0x90
/* GET_REPORT 请求长度：2 字节载荷 + 1 字节 Report ID 头部 */
#define BT_CONN_BATTERY_REPORT_REQ_LEN (A3203_BATTERY_REPORT_LEN + 1)

/* 上游 LED 写回队列深度（电平触发，只保留最新一份） */
#define BT_CONN_LED_QUEUE_LEN 1
/* 上游 LED 写回任务栈大小（字节） */
#define BT_CONN_LED_TASK_STACK 3072
/* 上游 LED 写回任务优先级 */
#define BT_CONN_LED_TASK_PRIORITY 4
/* 上游 LED 写回份数：单次中断写入偶发丢失，连续双写实现 100% 点亮 */
#define BT_CONN_LED_OUTPUT_COPIES 2
/* 双写两份之间的微小延时（毫秒） */
#define BT_CONN_LED_OUTPUT_COPY_DELAY_MS 25
/* 上游 LED 写入的最大重试次数 */
#define BT_CONN_LED_OUTPUT_MAX_ATTEMPTS 4

/* 连接状态 + 保护它的互斥锁（HTTP 任务读、蓝牙/事件任务写） */
static SemaphoreHandle_t s_lock = NULL;
static bt_conn_state_t s_state = BT_CONN_STATE_IDLE;
static char s_bda[18] = "";          /* 用户想要的连接目标地址 */
static char s_name[249] = "";
static esp_hidh_dev_t *s_dev = NULL; /* 当前已连接的 HID 设备，NULL 表示没有 */
static bool s_hidh_started = false;  /* Classic HID Host 是否已启动就绪 */
static bool s_closing = false;       /* 是否已发出关闭但还没收到 CLOSE 事件 */
static int s_retries_left = 0;       /* 当前这次连接还剩几次重试机会 */
static bool s_retry_scheduled = false; /* 是否已有一个重试任务在排队 */
static char s_auto_bda[18] = "";     /* NVS 里保存的上游键盘地址，空=不自动连 */
static bool s_user_disconnect = false; /* 用户是否主动断开（不再自动重连） */
static uint8_t s_transport = ESP_HID_TRANSPORT_BT, s_addr_type;
static uint8_t s_auto_transport = ESP_HID_TRANSPORT_BT, s_auto_addr_type;
static bool s_stack_ready;
static uint32_t s_keyboard_rx;
static bool s_keyboard_down, s_keyboard_wait_release;
#ifdef ESP_PLATFORM
static esp_bd_addr_t s_ble_peer;
static bool s_ble_peer_valid;
#endif
static esp_err_t connect_target(const char *bda, uint8_t transport, uint8_t addr_type);
static bool s_is_trackpad = false;
static bool s_pointer_wait_release = false;
static uint8_t s_pointer_buttons = 0;
static uint32_t s_pointer_rx, s_pointer_tx, s_pointer_moves, s_pointer_clicks;

/* 电量快照 GET_REPORT 是否在途（用于过滤 FEATURE 事件里的响应） */
static bool s_battery_snapshot_pending = false;
/* 上游 LED 写回队列（电平触发，只保留最新一份），由独立任务双写 */
static QueueHandle_t s_led_queue = NULL;

/* 重试任务（定义在后面，先声明给 schedule_retry 用） */
static void conn_retry_task(void *arg);

/* 把 6 字节蓝牙地址转成 "aa:bb:cc:dd:ee:ff" 字符串 */
static void bda_to_str(const esp_bd_addr_t *bda, char *buf, size_t len)
{
    snprintf(buf, len, "%02x:%02x:%02x:%02x:%02x:%02x",
             (*bda)[0], (*bda)[1], (*bda)[2], (*bda)[3], (*bda)[4], (*bda)[5]);
}

/* 把 "aa:bb:cc:dd:ee:ff" 字符串解析成 6 字节地址，成功返回 0 */
static int str_to_bda(const char *str, esp_bd_addr_t out)
{
    if (str == NULL || strlen(str) != 17) {
        return -1;
    }
    unsigned int b[6];
    if (sscanf(str, "%2x:%2x:%2x:%2x:%2x:%2x",
               &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) != 6) {
        return -1;
    }
    for (int i = 0; i < 6; i++) {
        out[i] = (uint8_t)b[i];
    }
    return 0;
}

/* 加锁更新状态（蓝牙/事件任务写） */
static void set_state(bt_conn_state_t st)
{
    if (s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state = st;
    xSemaphoreGive(s_lock);
}

/* 加锁更新"已连接"的信息（设备指针/地址/名字），并清掉重试机会 */
static void set_connected(esp_hidh_dev_t *dev, const esp_bd_addr_t *bda,
                          const char *name)
{
    char bda_str[18];
    bda_to_str(bda, bda_str, sizeof(bda_str));

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_state = BT_CONN_STATE_CONNECTED;
    s_dev = dev;
    s_closing = false;
    snprintf(s_bda, sizeof(s_bda), "%s", bda_str);
    snprintf(s_name, sizeof(s_name), "%s", name ? name : "");
    s_retries_left = 0;
    s_retry_scheduled = false;
    xSemaphoreGive(s_lock);
}

/* ---- 上游键盘地址的 NVS 持久化 ---- */
static void upstream_save(const char *bda)
{
    nvs_handle_t h;
    if (nvs_open("upstream", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, "bda", bda);
        nvs_set_i8(h, "transport", (int8_t)s_transport);
        nvs_set_i8(h, "addr_type", (int8_t)s_addr_type);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void upstream_load(void)
{
    nvs_handle_t h;
    if (nvs_open("upstream", NVS_READONLY, &h) == ESP_OK) {
        size_t len = sizeof(s_auto_bda);
        if (nvs_get_str(h, "bda", s_auto_bda, &len) != ESP_OK) {
            s_auto_bda[0] = '\0';
        }
        int8_t transport = ESP_HID_TRANSPORT_BT, addr_type = 0;
        nvs_get_i8(h, "transport", &transport);
        nvs_get_i8(h, "addr_type", &addr_type);
        s_auto_transport = transport == ESP_HID_TRANSPORT_BLE ? transport : ESP_HID_TRANSPORT_BT;
        s_auto_addr_type = addr_type >= 0 && addr_type <= 3 ? addr_type : 0;
        nvs_close(h);
    }
    if (s_auto_bda[0] != '\0') {
        ESP_LOGI(TAG, "Saved upstream keyboard: %s (will auto-connect)", s_auto_bda);
    }
}

/*
 * 自动重连任务：周期检查，若满足"HID Host 就绪、用户未主动断开、有保存的键盘、
 * 当前空闲/断开"就发起连接。上电后第一次周期也能兜底重连。
 */
static void upstream_auto_task(void *arg)
{
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(BT_CONN_AUTO_RETRY_MS));
        char bda[18] = "";
        bool want = false;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        want = s_stack_ready && s_hidh_started && !s_user_disconnect && s_auto_bda[0] != '\0' &&
               (s_state == BT_CONN_STATE_IDLE ||
                s_state == BT_CONN_STATE_DISCONNECTED);
        if (want) {
            snprintf(bda, sizeof(bda), "%s", s_auto_bda);
        }
        xSemaphoreGive(s_lock);
        if (want) {
            ESP_LOGI(TAG, "Auto-connecting to upstream %s ...", bda);
            connect_target(bda, s_auto_transport, s_auto_addr_type);
        }
    }
}

/* 把一帧 HID 报告按十六进制拼成字符串（供日志使用） */
static void format_hex(const uint8_t *data, size_t len, char *out, size_t out_len)
{
    size_t h = 0;
    for (size_t i = 0; i < len && h + 3 < out_len; i++) {
        h += (size_t)snprintf(out + h, out_len - h, "%02x ", data[i]);
    }
}

/*
 * 上游 LED 写回任务：把 Mac 下发的 Caps Lock 状态写回上游 Magic Keyboard。
 *
 * 【A3203 固件 LED 输出特性】
 * 1. A3203 不支持在 HID Control 端点执行 SET_REPORT，必须走 Classic HID
 *    Interrupt 通道发送 Output Report（Report ID 1，1 字节 LED 掩码）；
 * 2. 蓝牙信道拥塞时单次中断写入偶发丢失，这里连续双写（间隔 25ms），
 *    最多 4 次重试，保证实体 Caps Lock 指示灯 100% 点亮/熄灭；
 * 3. 若重试期间 Mac 又下发了新状态（快速连按 Caps Lock），立即丢弃旧状态
 *    重置计数，改发最新状态。
 */
static void led_relay_task(void *arg)
{
    (void)arg;
    uint8_t leds;

    for (;;) {
        if (xQueueReceive(s_led_queue, &leds, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        unsigned attempt = 0;
        unsigned copies_sent = 0;
        bool offline = false;

        while (copies_sent < BT_CONN_LED_OUTPUT_COPIES &&
               attempt < BT_CONN_LED_OUTPUT_MAX_ATTEMPTS) {
            /* 检查是否有更新的 LED 状态到达（电平触发，丢弃旧状态） */
            uint8_t newer;
            while (xQueueReceive(s_led_queue, &newer, 0) == pdTRUE) {
                leds = newer;
                attempt = 0;
                copies_sent = 0;
            }

            esp_hidh_dev_t *dev = NULL;
            esp_err_t err = ESP_ERR_INVALID_STATE;
            /* output_set 只是向 BTC 任务投递消息、执行极快，放进锁内执行，
             * 避免与 CLOSE 事件里 s_dev 置空 + 释放设备内存竞争导致 UAF */
            xSemaphoreTake(s_lock, portMAX_DELAY);
            dev = s_dev;
            if (dev != NULL) {
                err = esp_hidh_dev_output_set(
                    dev, BT_CONN_KEYBOARD_REPORT_MAP, BT_CONN_KEYBOARD_REPORT_ID,
                    &leds, sizeof(leds));
            }
            xSemaphoreGive(s_lock);

            if (dev == NULL) {
                /* 上游键盘离线：丢弃本次写回 */
                ESP_LOGW(TAG, "LED write skipped, upstream offline (leds=0x%02x)", leds);
                offline = true;
                break;
            }

            attempt++;
            if (err == ESP_OK) {
                copies_sent++;
            } else {
                ESP_LOGW(TAG, "LED write failed: %s (leds=0x%02x)",
                         esp_err_to_name(err), leds);
            }

            if (copies_sent < BT_CONN_LED_OUTPUT_COPIES &&
                    attempt < BT_CONN_LED_OUTPUT_MAX_ATTEMPTS) {
                vTaskDelay(pdMS_TO_TICKS(BT_CONN_LED_OUTPUT_COPY_DELAY_MS));
            }
        }

        ESP_LOGI(TAG, "LED write-back leds=0x%02x copies=%u/%u attempt=%u%s",
                 leds, copies_sent, BT_CONN_LED_OUTPUT_COPIES, attempt,
                 offline ? " (offline)" : "");
    }
}

/*
 * 向上游键盘发起一次电池电量快照请求（GET_REPORT，Report ID 0x90）。
 * 键盘可能只在电量变化时才主动上报，主动拉一次能让 Mac 尽快显示真实电量。
 * 返回在 FEATURE 事件里处理，同时只能有一个请求在途。
 */
static void request_battery_snapshot(esp_hidh_dev_t *dev)
{
    if (dev == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool pending = s_battery_snapshot_pending;
    if (!pending) {
        s_battery_snapshot_pending = true;
    }
    xSemaphoreGive(s_lock);
    if (pending) {
        return;
    }

    esp_err_t err = esp_hidh_dev_get_report(
        dev, BT_CONN_KEYBOARD_REPORT_MAP, BT_CONN_BATTERY_REPORT_ID,
        ESP_HID_REPORT_TYPE_INPUT, BT_CONN_BATTERY_REPORT_REQ_LEN);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "battery snapshot request failed: %s", esp_err_to_name(err));
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_battery_snapshot_pending = false;
        xSemaphoreGive(s_lock);
    } else {
        ESP_LOGI(TAG, "battery snapshot requested (rid=0x90)");
    }
}

/*
 * 连接失败后的重试调度（在蓝牙/事件任务里调用）。
 * 如果还在"连接中"状态且没重试完，就起一个任务等一会再连一次；
 * 重试机会用完则把状态置为已断开。配对失败会先取消重试，不会走到这里。
 */
static void schedule_retry(void)
{
    bool go = false;
    bool already = false;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_state != BT_CONN_STATE_CONNECTING) {
        xSemaphoreGive(s_lock);
        return;
    }
    if (s_retry_scheduled) {
        already = true;            /* 已有一个重试在排队，等着就行 */
    } else if (s_retries_left > 0) {
        s_retries_left--;
        s_retry_scheduled = true;
        go = true;
    }
    xSemaphoreGive(s_lock);

    if (already) {
        return;
    }
    if (!go) {
        ESP_LOGE(TAG, "Connect failed, no retries left");
        set_state(BT_CONN_STATE_DISCONNECTED);
        return;
    }

    ESP_LOGW(TAG, "Connect failed, retrying in %d ms (%d left)...",
             BT_CONN_RETRY_DELAY_MS, s_retries_left);
    if (xTaskCreate(conn_retry_task, "bt_conn_rt", 6144, NULL, 5, NULL) != pdPASS) {
        set_state(BT_CONN_STATE_DISCONNECTED);
    }
}

/* 向目标设备发起一次 esp_hidh 连接（失败时安排重试） */
static void do_open_target(void)
{
    esp_bd_addr_t addr;
    char bda[18] = "";
    uint8_t transport, addr_type;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_state == BT_CONN_STATE_CONNECTING) {
        snprintf(bda, sizeof(bda), "%s", s_bda);
    }
    transport = s_transport;
    addr_type = s_addr_type;
    xSemaphoreGive(s_lock);

    if (bda[0] == '\0' || str_to_bda(bda, addr) != 0) {
        return;
    }

#ifdef ESP_PLATFORM
    if (transport == ESP_HID_TRANSPORT_BLE) esp_ble_gap_stop_scanning();
#endif
#ifdef ESP_PLATFORM
    esp_hidh_dev_t *dev = bridge_hid_open(addr, transport, addr_type);
#else
    esp_hidh_dev_t *dev = esp_hidh_dev_open(addr, transport, addr_type);
#endif
    if (dev == NULL) {
        ESP_LOGE(TAG, "esp_hidh_dev_open failed (maybe still tearing down old)");
        schedule_retry();
    }
}

/* 重试任务：等一小段让对端设备就绪，然后重新发起连接 */
static void conn_retry_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(BT_CONN_RETRY_DELAY_MS));

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_retry_scheduled = false;
    xSemaphoreGive(s_lock);

    do_open_target();
    vTaskDelete(NULL);
}

/*
 * esp_hidh 事件回调。OPEN / CLOSE / INPUT 都从这里来。
 * 注意：运行在 esp_hidh 自己创建的事件任务里，不要做耗时操作。
 */
#ifdef ESP_PLATFORM
static void bridge_gattc_cb(esp_gattc_cb_event_t event, esp_gatt_if_t iface,
                            esp_ble_gattc_cb_param_t *param)
{
    if (!battery_monitor_gattc_event(event, iface, param))
        esp_hidh_gattc_event_handler(event, iface, param);
}
#endif

static void hidh_cb(void *handler_args, esp_event_base_t base,
                    int32_t id, void *event_data)
{
    (void)handler_args;
    (void)base;
    esp_hidh_event_t event = (esp_hidh_event_t)id;
    esp_hidh_event_data_t *param = (esp_hidh_event_data_t *)event_data;
#ifdef ESP_PLATFORM
    if (trackpad_link_hid_event(event, param)) return;
#endif

    switch (event) {
    case ESP_HIDH_START_EVENT:
        /* Classic HID Host 启动完成，之后才能发起连接 */
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_hidh_started = (param->start.status == ESP_OK);
        xSemaphoreGive(s_lock);
        ESP_LOGI(TAG, "HID host started: %s", esp_err_to_name(param->start.status));
        /* Reconnect from the worker after both Classic and BLE HID are ready. */
        break;

    case ESP_HIDH_OPEN_EVENT: {
        /* 与键盘建立 HID 逻辑连接（成功或失败） */
        if (param->open.status != ESP_OK) {
            const uint8_t *failed_bda = param->open.dev ? esp_hidh_dev_bda_get(param->open.dev) : NULL;
            char failed[18] = "";
            if (failed_bda) bda_to_str((const esp_bd_addr_t *)failed_bda, failed, sizeof(failed));
            xSemaphoreTake(s_lock, portMAX_DELAY);
            bool stale_failure = failed[0] && strcmp(failed, s_bda) != 0;
            xSemaphoreGive(s_lock);
            if (stale_failure) {
                ESP_LOGI(TAG, "Ignored failed open from previous target %s", failed);
                break;
            }
            ESP_LOGE(TAG, "HID open failed: %s", esp_err_to_name(param->open.status));
            schedule_retry();
            break;
        }

        /* 只接受"当前正在连接的目标设备"的打开事件。
         * 旧目标的迟到 OPEN / 用户断开后的迟到 OPEN 一律关掉。 */
        const uint8_t *bda = esp_hidh_dev_bda_get(param->open.dev);
        char bda_str[18] = "";
        if (bda != NULL) {
            bda_to_str((const esp_bd_addr_t *)bda, bda_str, sizeof(bda_str));
        }

        bool want_it;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        want_it = (s_state == BT_CONN_STATE_CONNECTING) &&
                  (bda_str[0] != '\0') && (strcmp(bda_str, s_bda) == 0);
        xSemaphoreGive(s_lock);

        if (!want_it) {
            ESP_LOGW(TAG, "Opened device %s is not the target, closing", bda_str);
            esp_hidh_dev_close(param->open.dev);
            break;
        }

        const char *name = esp_hidh_dev_name_get(param->open.dev);
        set_connected(param->open.dev, (const esp_bd_addr_t *)bda, name);
        ESP_LOGI(TAG, "Connected to %s (%s)", bda_str, name ? name : "?");
        uint16_t vid = esp_hidh_dev_vendor_id_get(param->open.dev);
        uint16_t pid = esp_hidh_dev_product_id_get(param->open.dev);
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_is_trackpad = vid == 0x004c && pid == 0x0265;
        s_keyboard_rx = 0;
        s_keyboard_down = s_keyboard_wait_release = false;
        s_pointer_buttons = 0;
        s_pointer_wait_release = false;
        s_pointer_rx = s_pointer_tx = s_pointer_moves = s_pointer_clicks = 0;
        xSemaphoreGive(s_lock);
        ESP_LOGI(TAG, "Upstream VID=%04x PID=%04x mode=%s", vid, pid,
                 s_is_trackpad ? "trackpad-relative" : "keyboard");

        /* 记住这台键盘，下次上电/断线自动重连 */
        xSemaphoreTake(s_lock, portMAX_DELAY);
        snprintf(s_auto_bda, sizeof(s_auto_bda), "%s", bda_str);
        s_auto_transport = s_transport;
        s_auto_addr_type = s_addr_type;
        s_user_disconnect = false;
        xSemaphoreGive(s_lock);
        upstream_save(bda_str);
#ifdef ESP_PLATFORM
        battery_monitor_attach(BATTERY_KEYBOARD, bda, name, s_transport==ESP_HID_TRANSPORT_BLE);
#endif

        /* 连接建立后：主动拉一次电池快照，并把 Mac 当前的 Caps Lock 状态
         * 同步回写，保证重连后指示灯和电量立即正确。 */
        if (s_transport == ESP_HID_TRANSPORT_BT) request_battery_snapshot(param->open.dev);
        uint8_t leds = 0;
        ble_hid_get_keyboard_leds(&leds);
        bt_conn_keyboard_led_update(leds);
        break;
    }

    case ESP_HIDH_INPUT_EVENT:
#ifdef ESP_PLATFORM
        xSemaphoreTake(s_lock, portMAX_DELAY);
        bool current_device = param->input.dev == s_dev && s_state == BT_CONN_STATE_CONNECTED;
        xSemaphoreGive(s_lock);
        if (!current_device) break;
#endif
        /* 键盘上报的 HID 输入报告（按键数据、电量等） */
        if (param->input.length > 0 && param->input.data != NULL) {
            if (s_is_trackpad && param->input.report_id == 2) {
                pointer_report_t event;
                if (pointer_report_decode(param->input.report_id, param->input.data,
                                          param->input.length, &event)) {
                    xSemaphoreTake(s_lock, portMAX_DELAY);
                    s_pointer_rx++;
                    if (event.dx || event.dy) s_pointer_moves++;
                    if (event.buttons && !s_pointer_buttons) s_pointer_clicks++;
                    s_pointer_buttons = event.buttons;
                    if (!event.buttons) s_pointer_wait_release = false;
                    if (s_pointer_wait_release) event.buttons = 0;
                    xSemaphoreGive(s_lock);
                    uint8_t report[7];
                    pointer_report_encode(&event, report);
                    if (ble_hid_pointer_report(report)) {
                        xSemaphoreTake(s_lock, portMAX_DELAY);
                        s_pointer_tx++;
                        xSemaphoreGive(s_lock);
                    }
                }
                break;
            }
            char hex[192];
            size_t len = param->input.length;
            if (len > 64) {
                len = 64; /* 日志只打前 64 字节，足够看按键数据 */
            }
            format_hex(param->input.data, len, hex, sizeof(hex));
            ESP_LOGD(TAG, "HID input(rid=%u len=%u): %s",
                     (unsigned)param->input.report_id, (unsigned)param->input.length,
                     hex);

            /*
             * 电池电量报告（Report ID 0x90，2 字节）：解析后写入下游
             * BLE Battery Service，让 Mac 显示妙控键盘的真实电量。
             * 电量变化时键盘会主动上报，连上后也会主动拉一次快照。
             */
            if (param->input.report_id == BT_CONN_BATTERY_REPORT_ID &&
                    param->input.length == A3203_BATTERY_REPORT_LEN) {
                uint8_t level = 0;
                uint8_t flags = 0;
                if (a3203_battery_report_decode(param->input.data,
                                                param->input.length,
                                                &level, &flags)) {
                    ESP_LOGI(TAG, "battery report: %u%% (flags=0x%02x)",
                             level, flags);
                    ble_hid_battery_update(level, flags);
                }
            }

            /*
             * 对 Report ID 1 的键盘输入报告做转换（8 字节 Boot / 9 字节 Report 模式）：
             * 调用 keyboard_report_translate_a3203() 生成下游 11 字节扩展报告，
             * 直接转发给 BLE HID 外设模块（ble_hid）下发给当前连接的 Mac。
             */
            bool keyboard_input = param->input.report_id == BT_CONN_KEYBOARD_REPORT_ID;
#ifdef ESP_PLATFORM
            if (s_transport == ESP_HID_TRANSPORT_BLE)
                keyboard_input = param->input.usage == ESP_HID_USAGE_KEYBOARD;
#endif
            if (!s_is_trackpad && keyboard_input &&
                    (param->input.length == A3203_BOOT_KEYBOARD_REPORT_LEN ||
                     param->input.length == A3203_REPORT_KEYBOARD_REPORT_LEN)) {
                uint8_t translated[BRIDGE_DOWNSTREAM_KEYBOARD_REPORT_LEN];
                char tx[64];
                bool translated_ok;
                if (s_transport == ESP_HID_TRANSPORT_BLE && param->input.length == 8) {
                    memset(translated, 0, sizeof(translated));
                    memcpy(translated, param->input.data, 8);
                    translated_ok = true;
                } else translated_ok = keyboard_report_translate_a3203(param->input.data,
                                                     param->input.length,
                                                     translated);
                if (translated_ok) {
                    bool down = false;
                    for (unsigned i = 0; i < sizeof(translated); i++)
                        if (i != 1 && translated[i]) down = true;
                    xSemaphoreTake(s_lock, portMAX_DELAY);
                    s_keyboard_rx++;
                    s_keyboard_down = down;
                    if (!down) s_keyboard_wait_release = false;
                    if (s_keyboard_wait_release) memset(translated, 0, sizeof(translated));
                    xSemaphoreGive(s_lock);
                    format_hex(translated, sizeof(translated), tx, sizeof(tx));
                    ESP_LOGD(TAG, "translated(11B): %s", tx);
                    ble_hid_keyboard_report(translated);
                }
            }
        }
        break;

    case ESP_HIDH_FEATURE_EVENT:
        /* 处理 Control 端点的控制事务返回（这里只关心电池 GET_REPORT 响应） */
        if (param->feature.trans_type == ESP_HID_TRANS_GET_REPORT &&
                param->feature.map_index == BT_CONN_KEYBOARD_REPORT_MAP &&
                param->feature.report_id == BT_CONN_BATTERY_REPORT_ID) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            bool pending = s_battery_snapshot_pending;
            s_battery_snapshot_pending = false;
            xSemaphoreGive(s_lock);

            if (pending && param->feature.status == ESP_OK &&
                    param->feature.length == A3203_BATTERY_REPORT_LEN &&
                    param->feature.data != NULL) {
                uint8_t level = 0;
                uint8_t flags = 0;
                if (a3203_battery_report_decode(param->feature.data,
                                                param->feature.length,
                                                &level, &flags)) {
                    ESP_LOGI(TAG, "battery snapshot: %u%% (flags=0x%02x)",
                             level, flags);
                    ble_hid_battery_update(level, flags);
                }
            } else if (pending) {
                ESP_LOGW(TAG, "battery snapshot failed (status=%s len=%u)",
                         esp_err_to_name(param->feature.status),
                         (unsigned)param->feature.length);
            }
        }
        break;

    case ESP_HIDH_CLOSE_EVENT: {
        const uint8_t *bda = esp_hidh_dev_bda_get(param->close.dev);
        char bda_str[18] = "";
        if (bda != NULL) {
            bda_to_str((const esp_bd_addr_t *)bda, bda_str, sizeof(bda_str));
        }
        xSemaphoreTake(s_lock, portMAX_DELAY);
        bool stale = !s_closing && strcmp(bda_str, s_bda) != 0;
        xSemaphoreGive(s_lock);
        if (stale) {
            ESP_LOGI(TAG, "Ignored close from previous target %s", bda_str);
            /* The ESP-IDF HID event wrapper releases the closed device. */
            break;
        }
#ifdef ESP_PLATFORM
        battery_monitor_detach(BATTERY_KEYBOARD);
#endif
        /* 连接关闭：旧设备此刻才真正从 HID Host 注销 */
        bool reopen = false;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_dev = NULL;
        s_closing = false;
        s_keyboard_down = s_keyboard_wait_release = false;
        reopen = (s_state == BT_CONN_STATE_CONNECTING); /* 用户还想要连接 */
        if (!reopen) {
            s_state = BT_CONN_STATE_DISCONNECTED;
        }
        xSemaphoreGive(s_lock);
        uint8_t release_keys[BLE_HID_KEYBOARD_REPORT_LEN] = {0};
        ble_hid_keyboard_report(release_keys);

        /* 设备已断开：清掉电量快照在途标记和待写回的 LED 状态 */
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_battery_snapshot_pending = false;
        xSemaphoreGive(s_lock);
        if (s_led_queue != NULL) {
            xQueueReset(s_led_queue);
        }

        ESP_LOGI(TAG, "HID closed: %s (status=%s)", bda_str,
                 esp_err_to_name(param->close.status));

        /* 注意：v6.1 起 esp_hidh_dev_free() 已是空操作，设备内存由框架的
         * postprocess 处理器在回调返回后自动释放（esp_hidh_dev_free_inner），
         * 这里无需再手动调用。 */

        /* 用户还在等连接：旧设备已注销，现在可以安全地重开目标设备 */
        if (reopen) {
            /* Return first so ESP-IDF can remove/free the old device before
             * another BLE link reuses its controller connection ID. */
            schedule_retry();
        }
        break;
    }

    default:
        break;
    }
}

/*
 * 配对相关事件的自动应答。由 bt_scan 的 GAP 回调转发进来。
 * 只对"正在连接的设备"自动确认，其它设备的请求一律拒绝，避免误配。
 */
void bt_conn_gap_event(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param)
{
#ifdef ESP_PLATFORM
    if (trackpad_link_gap_event(event, param)) return;
#endif
    switch (event) {
    case ESP_BT_GAP_PIN_REQ_EVT: {
        /* 老式设备要求 PIN。键盘一般用 "0000"，照例回给它 */
        if (param->pin_req.min_16_digit) {
            esp_bt_pin_code_t pin = { 0 };
            esp_bt_gap_pin_reply(param->pin_req.bda, true, 16, pin);
        } else {
            esp_bt_pin_code_t pin = { '0', '0', '0', '0' };
            esp_bt_gap_pin_reply(param->pin_req.bda, true, 4, pin);
        }
        ESP_LOGI(TAG, "PIN request, auto-reply 0000");
        break;
    }

    case ESP_BT_GAP_CFM_REQ_EVT: {
        /* SSP 数字确认。只自动确认我们正在连接的设备 */
        bool ours = false;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (s_state == BT_CONN_STATE_CONNECTING) {
            char req_bda[18];
            bda_to_str(&param->cfm_req.bda, req_bda, sizeof(req_bda));
            ours = (strcmp(req_bda, s_bda) == 0);
        }
        xSemaphoreGive(s_lock);

        if (ours) {
            ESP_LOGI(TAG, "SSP confirm %06" PRIu32 ", auto-accept",
                     param->cfm_req.num_val);
            esp_bt_gap_ssp_confirm_reply(param->cfm_req.bda, true);
        } else {
            ESP_LOGW(TAG, "SSP confirm from unknown device, rejecting");
            esp_bt_gap_ssp_confirm_reply(param->cfm_req.bda, false);
        }
        break;
    }

    case ESP_BT_GAP_KEY_NOTIF_EVT:
        /* SSP：对方把 passkey 给我们，记下来即可（键盘会在屏幕上显示） */
        ESP_LOGI(TAG, "SSP passkey notify: %06" PRIu32, param->key_notif.passkey);
        break;

    case ESP_BT_GAP_KEY_REQ_EVT:
        /* SSP：对方要求我们在本机输入 passkey。没有屏幕输入不了，拒绝 */
        ESP_LOGW(TAG, "SSP passkey requested, declining (no UI to enter it)");
        esp_bt_gap_ssp_passkey_reply(param->key_req.bda, false, 0);
        break;

    case ESP_BT_GAP_AUTH_CMPL_EVT: {
        /* 配对/认证完成 */
        if (param->auth_cmpl.stat == ESP_BT_STATUS_SUCCESS) {
            ESP_LOGI(TAG, "Pairing ok: %s", param->auth_cmpl.device_name);
        } else {
            ESP_LOGW(TAG, "Pairing failed, status=%d", param->auth_cmpl.stat);
            /* 配对失败不是"设备没回应"，重试也没意义，取消重试并断开 */
            xSemaphoreTake(s_lock, portMAX_DELAY);
            s_retries_left = 0;
            s_retry_scheduled = false;
            s_state = BT_CONN_STATE_DISCONNECTED;
            xSemaphoreGive(s_lock);
        }
        break;
    }

    default:
        break;
    }
}

esp_err_t bt_conn_init(void)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
        if (s_lock == NULL) {
            ESP_LOGE(TAG, "Create lock failed");
            return ESP_ERR_NO_MEM;
        }
    }

    /* LED 写回队列 + 独立任务：Mac 下发的 Caps Lock 状态双写回上游键盘 */
    if (s_led_queue == NULL) {
        s_led_queue = xQueueCreate(BT_CONN_LED_QUEUE_LEN, sizeof(uint8_t));
        if (s_led_queue == NULL) {
            ESP_LOGE(TAG, "Create LED queue failed");
            return ESP_ERR_NO_MEM;
        }
        if (xTaskCreate(led_relay_task, "bt_conn_led", BT_CONN_LED_TASK_STACK,
                        NULL, BT_CONN_LED_TASK_PRIORITY, NULL) != pdPASS) {
            ESP_LOGE(TAG, "Create LED relay task failed");
            return ESP_ERR_NO_MEM;
        }
    }

    /* 加载上次连接过的上游键盘地址，上电自动重连 */
    upstream_load();
    if (xTaskCreate(upstream_auto_task, "bt_conn_auto", 6144, NULL, 5, NULL) != pdPASS) {
        ESP_LOGW(TAG, "Create auto-reconnect task failed");
    }

    /* 初始化 Classic HID Host。esp_hidh 会自己注册事件回调和底层 profile */
    esp_hidh_config_t cfg = {
        .callback = hidh_cb,
        .event_stack_size = 4096,
        .callback_arg = NULL,
    };
    esp_err_t ret = ESP_OK;
#ifdef ESP_PLATFORM
    ret = bridge_hid_open_init();
    if (ret != ESP_OK) return ret;
    ret = battery_monitor_init();
    if (ret != ESP_OK) return ret;
    ret = trackpad_link_init();
    if (ret != ESP_OK) return ret;
    ret = esp_ble_gattc_register_callback(bridge_gattc_cb);
    if (ret != ESP_OK) return ret;
#endif
    ret = esp_hidh_init(&cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "esp_hidh_init failed: %s", esp_err_to_name(ret));
        return ret;
    }
    s_stack_ready = true;
#ifdef ESP_PLATFORM
    trackpad_link_ready();
#endif

    /* 老式设备（Legacy Pairing）用固定 PIN "0000"，配对时无需人工输入 */
    esp_bt_pin_code_t pin_code = { '0', '0', '0', '0' };
    ret = esp_bt_gap_set_pin(ESP_BT_PIN_TYPE_FIXED, 4, pin_code);

    /* SSP（Secure Simple Pairing）：把 IO 能力设成 DisplayYesNo。
     * Apple 键盘配对走的就是这套，设成它才能正确触发"数字确认"并自动应答。 */
    esp_bt_sp_param_t param_type = ESP_BT_SP_IOCAP_MODE;
    esp_bt_io_cap_t iocap = ESP_BT_IO_CAP_IO;
    ret = esp_bt_gap_set_security_param(param_type, &iocap, sizeof(uint8_t));
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Set SSP io cap failed: %s", esp_err_to_name(ret));
    }

    /* 把自己设为"可连接、不可发现"，作为连接发起方 */
    ret = esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Set scan mode failed: %s", esp_err_to_name(ret));
    }

    /* 把页超时调长一些（默认 5.12s），给休眠/唤醒中的键盘更多回应时间 */
    ret = esp_bt_gap_set_page_timeout(BT_CONN_PAGE_TIMEOUT);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Set page timeout failed: %s", esp_err_to_name(ret));
    }

    return ESP_OK;
}

static esp_err_t connect_target(const char *bda, uint8_t transport, uint8_t addr_type)
{
    esp_bd_addr_t addr;
    if (bda == NULL || str_to_bda(bda, addr) != 0) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_hidh_dev_t *old_dev = NULL;
    bool direct_open = false;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_hidh_started) {
        xSemaphoreGive(s_lock);
        ESP_LOGE(TAG, "HID host not started yet");
        return ESP_ERR_INVALID_STATE;
    }

    /* 已经连着同一个设备：直接算成功，不用来回断连 */
    if ((s_state == BT_CONN_STATE_CONNECTING ||
         (s_state == BT_CONN_STATE_CONNECTED && s_dev != NULL)) &&
        strcmp(s_bda, bda) == 0 && s_transport == transport) {
        xSemaphoreGive(s_lock);
        ESP_LOGI(TAG, "Already connected to %s", bda);
        return ESP_OK;
    }

    /* 记录新的连接目标 */
    snprintf(s_bda, sizeof(s_bda), "%s", bda);
    s_transport = transport;
    s_addr_type = addr_type;
#ifdef ESP_PLATFORM
    if (transport == ESP_HID_TRANSPORT_BLE) {
        memcpy(s_ble_peer, addr, 6);
        s_ble_peer_valid = true;
    }
#endif
    s_name[0] = '\0';
    s_retries_left = BT_CONN_MAX_RETRIES;
    s_retry_scheduled = false;
    s_user_disconnect = false; /* 用户主动发起连接，恢复自动重连意愿 */
    s_state = BT_CONN_STATE_CONNECTING;

    if (s_dev != NULL) {
        /* 有旧连接：先关掉，等 CLOSE 事件回来后自动重开新目标 */
        old_dev = s_dev;
        s_dev = NULL;
        s_closing = true;
    } else if (!s_closing) {
        /* 空闲且没有正在收尾的关闭：直接发起连接 */
        direct_open = true;
    }
    /* 若 s_closing 为 true（上一步断开还没收尾），就等 CLOSE 事件驱动重开 */
    xSemaphoreGive(s_lock);

    /* 作为连接发起方，把自己设为可连接；同时把扫描停掉，
     * 避免扫描（inquiry）和连接（page）打架 */
    bt_scan_stop();
    bool classic_connectable = transport == ESP_HID_TRANSPORT_BT;
#ifdef ESP_PLATFORM
    classic_connectable = classic_connectable || trackpad_link_enabled();
#endif
    esp_bt_gap_set_scan_mode(classic_connectable ?
                            ESP_BT_CONNECTABLE : ESP_BT_NON_CONNECTABLE,
                            ESP_BT_NON_DISCOVERABLE);

    if (old_dev != NULL) {
        ESP_LOGI(TAG, "Closing old connection, will reconnect to %s", bda);
        esp_hidh_dev_close(old_dev);
        return ESP_OK;
    }

    if (direct_open) {
        ESP_LOGI(TAG, "Connecting to %s ...", bda);
        do_open_target();
    }
    return ESP_OK;
}

esp_err_t bt_conn_disconnect(void)
{
    esp_hidh_dev_t *dev = NULL;
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        dev = s_dev;
        s_dev = NULL;
        s_retries_left = 0;            /* 用户主动断开：取消一切重试 */
        s_retry_scheduled = false;
        s_user_disconnect = true;      /* 用户主动断开：不自动重连 */
        if (dev != NULL) {
            s_closing = true;          /* 等 CLOSE 事件收尾 */
        }
        s_state = BT_CONN_STATE_DISCONNECTED;
        xSemaphoreGive(s_lock);
    }

    if (dev != NULL) {
        ESP_LOGI(TAG, "Closing HID connection");
        esp_hidh_dev_close(dev);
    }
    return ESP_OK;
}

esp_err_t bt_conn_get_status(bt_conn_status_t *status)
{
    if (status == NULL || s_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    status->state = s_state;
    snprintf(status->bda, sizeof(status->bda), "%s", s_bda);
    snprintf(status->name, sizeof(status->name), "%s", s_name);
    status->is_trackpad = s_is_trackpad;
    status->pointer_rx = s_pointer_rx;
    status->pointer_tx = s_pointer_tx;
    status->pointer_moves = s_pointer_moves;
    status->pointer_clicks = s_pointer_clicks;
    status->transport = s_transport;
    status->keyboard_rx = s_keyboard_rx;
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

/* 把 Mac 下发的键盘 LED 状态写回上游 Magic Keyboard（异步，电平触发） */
esp_err_t bt_conn_keyboard_led_update(uint8_t keyboard_leds)
{
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        bool trackpad = s_is_trackpad || s_transport == ESP_HID_TRANSPORT_BLE;
        xSemaphoreGive(s_lock);
        if (trackpad) return ESP_OK;
    }
    if (s_led_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xQueueOverwrite(s_led_queue, &keyboard_leds) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void bt_conn_pointer_switch_prepare(void)
{
#ifdef ESP_PLATFORM
    trackpad_link_switch_prepare();
#endif
    if (s_lock == NULL) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_pointer_wait_release = s_pointer_buttons != 0;
    s_keyboard_wait_release = s_keyboard_down;
    xSemaphoreGive(s_lock);
}

esp_err_t bt_conn_connect(const char *bda)
{
    return connect_target(bda, ESP_HID_TRANSPORT_BT, 0);
}

esp_err_t bt_conn_connect_ble(const char *bda, uint8_t addr_type)
{
    if (addr_type > 3) return ESP_ERR_INVALID_ARG;
    return connect_target(bda, ESP_HID_TRANSPORT_BLE, addr_type);
}

#ifdef ESP_PLATFORM
esp_err_t bt_conn_describe(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_dev == NULL) {
        xSemaphoreGive(s_lock);
        return ESP_ERR_INVALID_STATE;
    }
    esp_hidh_dev_dump(s_dev, stdout);
    size_t count = 0;
    esp_hid_raw_report_map_t *maps = NULL;
    if (esp_hidh_dev_report_maps_get(s_dev, &count, &maps) == ESP_OK) {
        for (size_t m = 0; m < count; m++) {
            for (size_t pos = 0; pos < maps[m].len; pos += 32) {
                char raw[100] = {0}; size_t length = maps[m].len - pos;
                if (length > 32) length = 32;
                format_hex(maps[m].data + pos, length, raw, sizeof(raw));
                ESP_LOGI(TAG, "MAP %u %u %s", (unsigned)m, (unsigned)pos, raw);
            }
        }
    }
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

bool bt_conn_handle_ble_gap_event(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param)
{
    if (trackpad_link_ble_gap_event(event, param)) return true;
    uint8_t *peer = NULL;
    switch (event) {
    case ESP_GAP_BLE_SEC_REQ_EVT: peer = param->ble_security.ble_req.bd_addr; break;
    case ESP_GAP_BLE_NC_REQ_EVT:
    case ESP_GAP_BLE_PASSKEY_NOTIF_EVT: peer = param->ble_security.key_notif.bd_addr; break;
    case ESP_GAP_BLE_AUTH_CMPL_EVT: peer = param->ble_security.auth_cmpl.bd_addr; break;
    default: return false;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool upstream = s_ble_peer_valid && memcmp(s_ble_peer, peer, 6) == 0;
    xSemaphoreGive(s_lock);
    if (!upstream) return false;
    if (event == ESP_GAP_BLE_SEC_REQ_EVT) esp_ble_gap_security_rsp(peer, true);
    else if (event == ESP_GAP_BLE_NC_REQ_EVT) esp_ble_confirm_reply(peer, true);
    else if (event == ESP_GAP_BLE_PASSKEY_NOTIF_EVT)
        ESP_LOGI(TAG, "LOFREE PAIRING: type %06" PRIu32 " then Enter on the keyboard",
                 param->ble_security.key_notif.passkey);
    else if (event == ESP_GAP_BLE_AUTH_CMPL_EVT)
        ESP_LOGI(TAG, "Upstream BLE authentication success=%d reason=0x%02x",
                 param->ble_security.auth_cmpl.success, param->ble_security.auth_cmpl.fail_reason);
    return true;
}
#endif
