/*
 * main.c - 程序入口
 *
 * 流程：
 *   1. 初始化 NVS（WiFi 需要）
 *   2. 调用 bt_scan_init() 初始化蓝牙发现模块（不自动开始扫描）
 *   3. 调用 http_server_start() 启动 WiFi + HTTP 服务器
 *
 * 之后通过 HTTP 控制扫描与连接：
 *   POST /scan/start   开始扫描（并清空上一次结果）
 *   POST /scan/stop    停止扫描
 *   GET  /devices      返回扫描到的所有设备（JSON）
 *   POST /connect      请求体 {"bda":"aa:bb:cc:dd:ee:ff"}，连这个设备
 *   POST /disconnect   断开当前连接
 *   GET  /status       返回当前连接状态
 *
 * 板子连路由器（STA），路由器 SSID/密码用 menuconfig 配置；
 * 连上后日志打印板子 IP，电脑浏览器访问 http://<板子IP>。
 */

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "bt_scan.h"
#include "bt_conn.h"
#include "ble_hid.h"
#include "target_store.h"
#include "http_server.h"

static const char *TAG = "main";

/*
 * 自动绑定的 NVS 写入请求：配对事件跑在蓝牙任务里（栈浅、且 flash 写会阻塞毫秒级），
 * 所以把 target_store_set_slot 派发到专用工作线程执行，蓝牙回调只做一次队列投递。
 */
typedef struct {
    uint8_t slot;
    char bda[TARGET_BDA_MAX];
    char name[TARGET_NAME_MAX + 1];
} slot_bind_req_t;

static QueueHandle_t s_bind_queue = NULL;

static void slot_bind_task(void *arg)
{
    (void)arg;
    slot_bind_req_t req;
    for (;;) {
        if (xQueueReceive(s_bind_queue, &req, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        if (target_store_set_slot(req.slot, req.bda, req.name) == ESP_OK) {
            ESP_LOGI(TAG, "Auto-bound Mac to slot %d: %s (%s)",
                     req.slot, req.name, req.bda);
        } else {
            ESP_LOGW(TAG, "Auto-bind Mac to slot %d failed", req.slot);
        }
    }
}

/*
 * Mac 配对成功后，若当前激活的是一个"空槽位"（配对模式），就自动把它绑定到
 * 该槽位，实现"激活空槽 → 连上的 Mac 成为这台"。运行在蓝牙事件任务里，
 * 只做快速判断 + 一次队列投递，真正的 NVS 写入交给 slot_bind_task。
 */
static void on_ble_peer_paired(const char *bda, bool authenticated)
{
    if (!authenticated || bda == NULL || bda[0] == '\0') {
        return;
    }

    target_store_snapshot_t snap;
    target_store_snapshot(&snap);

    /* 这台 Mac 已绑定在某个槽位：不重复占用其它槽位 */
    for (int i = 0; i < TARGET_SLOT_COUNT; i++) {
        if (strcmp(snap.slots[i].bda, bda) == 0) {
            ESP_LOGI(TAG, "Mac %s already bound to slot %d, skip auto-bind", bda, i);
            return;
        }
    }

    if (snap.active_slot >= 0 && snap.active_slot < TARGET_SLOT_COUNT &&
            snap.slots[snap.active_slot].bda[0] == '\0') {
        /* 活动槽位是空的 → 派发绑定请求给工作线程（不在蓝牙回调里写 flash） */
        slot_bind_req_t req;
        req.slot = (uint8_t)snap.active_slot;
        snprintf(req.bda, sizeof(req.bda), "%s", bda);
        snprintf(req.name, sizeof(req.name), "Mac %s", bda);
        if (s_bind_queue != NULL && xQueueSend(s_bind_queue, &req, 0) == pdPASS) {
            ESP_LOGI(TAG, "Auto-bind queued for slot %d: %s", req.slot, bda);
        } else {
            ESP_LOGW(TAG, "Auto-bind queue unavailable/full, dropping slot %d",
                     req.slot);
        }
    } else {
        ESP_LOGI(TAG, "Mac paired: %s (active slot not empty, not binding)", bda);
    }
}

/*
 * 应用当前活动槽位的连接策略：
 *   - 槽位为空（配对模式）或 -1（不限制）→ 允许任意 Mac
 *   - 槽位已绑定 → 白名单只放行该 Mac，并断开当前其它 Mac
 */
static void apply_active_slot_policy(void)
{
    int8_t active = -1;
    target_store_get_active_slot(&active);

    if (active < 0 || active >= TARGET_SLOT_COUNT) {
        /* 不限模式：用槽 0（公共地址）身份，允许任意 Mac */
        ble_hid_switch_slot(0);
        ble_hid_set_active_peer(NULL);
        return;
    }

    /* 切换本机身份到活动槽位对应的地址 */
    ble_hid_switch_slot((uint8_t)active);

    char bda[TARGET_BDA_MAX] = "";
    bool occupied = target_store_get_slot_bda((uint8_t)active, bda, sizeof(bda));
    ble_hid_set_active_peer(occupied ? bda : NULL);
}

/*
 * 蓝牙扫描模块发现设备后，会回调这个函数。
 * 参数 dev 是一个结构体指针，里面装着这个设备的所有信息。
 * 注意：这个函数运行在蓝牙事件的任务里，不要在函数里做耗时的操作。
 */
static void on_bt_device(const bt_scan_device_t *dev)
{
    /* 情况一：这是"名字补全"通知（设备广播里没带名字，我们主动去问，问到了） */
    if (dev->is_name_report) {
        if (dev->has_name) {
            ESP_LOGI(TAG, "[NAME] %s = %s", dev->bda, dev->name);
        } else {
            ESP_LOGI(TAG, "[NAME] %s = (failed)", dev->bda);
        }
        return;
    }

    /* 情况二：这是一个完整的设备发现，把所有信息打印成一行 */
    char rssi_str[16];
    if (dev->has_rssi) {
        snprintf(rssi_str, sizeof(rssi_str), "%d dBm", dev->rssi);
    } else {
        snprintf(rssi_str, sizeof(rssi_str), "n/a");
    }

    ESP_LOGI(TAG, "[DEV] MAC=%s | Name=%s | COD=0x%06x | Major=%s | Minor=%s | Srvc=%s | RSSI=%s",
             dev->bda,                                    /* 设备地址 */
             dev->has_name ? dev->name : "-",             /* 设备名字，没有就显示 - */
             (unsigned)dev->cod,                          /* 设备类别码（十六进制） */
             dev->has_cod ? dev->major : "-",             /* 主类别（可读字符串） */
             dev->has_cod ? dev->minor : "-",             /* 子类别（可读字符串） */
             dev->has_cod ? dev->srvc : "-",              /* 服务类别（可读字符串） */
             rssi_str);                                   /* 信号强度 */
}
    
/*
 * Mac 通过 BLE 下发了键盘 LED Output 报告（Caps Lock 亮灭）：
 * 转给上游连接模块（bt_conn）写回妙控键盘的实体指示灯。
 * 运行在蓝牙事件任务里，只做一次队列投递。
 */
static void on_mac_keyboard_led(uint8_t keyboard_leds, void *context)
{
    (void)context;
    bt_conn_keyboard_led_update(keyboard_leds);
}

/*
 * 程序入口。
 * ESP-IDF 启动流程：上电 -> 跑系统初始化 -> 最后调用 app_main()。
 */
void app_main(void)
{
    /* 0. WiFi 需要 NVS 存储配置，先初始化；首次使用可能分区尺寸不匹配，擦掉重来 */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    /* 1. 初始化蓝牙发现模块，告诉它"发现设备后回调 on_bt_device" */
    ret = bt_scan_init(on_bt_device);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "bt_scan_init failed: %s", esp_err_to_name(ret));
        return;
    }

    /* 2. 初始化蓝牙连接模块（L2CAP + 配对自动应答），在 bt_scan_init 之后调用 */
    ret = bt_conn_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "bt_conn_init failed: %s", esp_err_to_name(ret));
        return;
    }

    /* 2.5 初始化 BLE HID 键盘外设（对 Mac 提供 BLE 键盘），在 Bluedroid 启用后调用 */
    ret = ble_hid_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "ble_hid_init failed: %s", esp_err_to_name(ret));
        return;
    }

    /* 2.6 加载目标 Mac 槽位，并恢复上次的活动槽位连接策略 */
    ret = target_store_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "target_store_init failed: %s", esp_err_to_name(ret));
        return;
    }
    apply_active_slot_policy();

    /* 自动绑定的 NVS 写入工作线程（配对事件在蓝牙任务里触发，把 flash 写派发到这里） */
    s_bind_queue = xQueueCreate(4, sizeof(slot_bind_req_t));
    if (s_bind_queue == NULL) {
        ESP_LOGW(TAG, "Create bind queue failed, auto-bind disabled");
    } else if (xTaskCreate(slot_bind_task, "slot_bind", 3072, NULL, 5, NULL) != pdPASS) {
        ESP_LOGW(TAG, "Create bind task failed, auto-bind disabled");
    }

    /* Mac 配对成功后自动绑定到活动空槽位 */
    ble_hid_peer_callback_set(on_ble_peer_paired);

    /* Mac 下发 Caps Lock 等 LED 状态时，回写给妙控键盘实体指示灯 */
    ble_hid_keyboard_led_callback_set(on_mac_keyboard_led, NULL);

    /* 3. 启动 WiFi + HTTP 服务器，注册扫描、设备列表、连接等接口 */
    ret = http_server_start();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "http_server_start failed: %s", esp_err_to_name(ret));
        return;
    }

    /* 4. 不自动开始扫描，等待 HTTP 命令触发。 */
    ESP_LOGI(TAG, "Ready. POST /scan/start to begin, GET /devices to list, "
                  "POST /connect {\"bda\":\"...\"} to connect, GET /status to check.");
}
