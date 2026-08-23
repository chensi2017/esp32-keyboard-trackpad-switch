/*
 * bt_scan.c - 经典蓝牙设备发现模块的实现
 *
 * 工作流程（了解这个能帮你读懂下面的代码）：
 *
 *   1. app_main 调用 bt_scan_init()：
 *        - 初始化蓝牙控制器（蓝牙硬件驱动）
 *        - 启用 Bluedroid 协议栈（ESP32 上负责处理蓝牙协议的软件层）
 *        - 注册回调函数 bt_gap_cb（蓝牙底层有事件发生时，会回调这个函数）
 *
 *   2. app_main 调用 bt_scan_start()：
 *        - 发起 inquiry（蓝牙官方的"发现附近设备"机制）
 *
 *   3. 之后一切由回调驱动：
 *        - 每次发现一个新设备 -> 底层回调 bt_gap_cb(ESP_BT_GAP_DISC_RES_EVT)
 *          -> on_discovery_result() 解析设备信息 -> 调用你注册的回调通知你
 *        - 如果设备没在广播里带名字 -> 自动发一个"名字请求"
 *        - 名字请求的结果 -> 回调 bt_gap_cb(ESP_BT_GAP_READ_REMOTE_NAME_EVT)
 *          -> on_name_result() -> 再调用你的回调通知你
 */

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_gap_bt_api.h"
#include "bt_scan.h"
#include "bt_conn.h"

static const char *TAG = "bt_scan";

/* 保存使用者（其它代码文件）注册的回调函数，发现设备时调用它 */
static bt_scan_cb_t s_cb = NULL;

/* 设备列表：发现到的设备会累积到这里，其它任务（如 HTTP）可以查询 */
static SemaphoreHandle_t s_dev_lock = NULL;
static bt_scan_device_t s_devices[BT_SCAN_MAX_DEVICES];
static size_t s_num_devices = 0;

/* 扫描开关。true 表示"扫描已开启"；停止后不再自动重启 */
static bool s_scan_enabled = false;

/*
 * 名字请求 FIFO：Bluedroid 底层同一时刻只支持一个 esp_bt_gap_read_remote_name，
 * 密集环境下多台设备同时不带广播名时，后发请求会直接失败被丢弃。
 * 这里把未带名的设备地址排进队列，收到 READ_REMOTE_NAME_EVT 后再出队读下一台。
 * 队列只被 GAP 回调（单一 BTC 任务）访问，无需加锁。
 */
#define BT_SCAN_NAME_QUEUE_LEN 16
static esp_bd_addr_t s_name_queue[BT_SCAN_NAME_QUEUE_LEN];
static int s_name_queue_head = 0;     /* 队头下标 */
static int s_name_queue_count = 0;    /* 当前排队数量 */
static bool s_name_req_pending = false; /* 是否有一个名字请求在途 */
static esp_bd_addr_t s_name_inflight;   /* 在途请求的设备地址 */

/*
 * 把 6 字节的蓝牙地址转成字符串形式，方便打印。
 * 例如 {0x4c,0x82,0x0c,0x1c,0x60,0x6d} -> "4c:82:0c:1c:60:6d"
 */
static void bda_to_str(esp_bd_addr_t *bda, char *buf, size_t len)
{
    snprintf(buf, len, "%02x:%02x:%02x:%02x:%02x:%02x",
             (*bda)[0], (*bda)[1], (*bda)[2], (*bda)[3], (*bda)[4], (*bda)[5]);
}

/*
 * 把 COD 里的"主设备类别"翻译成字符串。
 * 蓝牙协议里定义了几大类设备（手机、电脑、外设……），数字对应关系是固定的。
 */
static const char *major_dev_str(uint32_t cod)
{
    switch (esp_bt_gap_get_cod_major_dev(cod)) {
    case ESP_BT_COD_MAJOR_DEV_MISC:          return "Misc";        /* 杂项设备 */
    case ESP_BT_COD_MAJOR_DEV_COMPUTER:      return "Computer";    /* 电脑 */
    case ESP_BT_COD_MAJOR_DEV_PHONE:         return "Phone";       /* 手机 */
    case ESP_BT_COD_MAJOR_DEV_LAN_NAP:       return "LAN/NAP";     /* 网络设备 */
    case ESP_BT_COD_MAJOR_DEV_AV:            return "Audio/Video"; /* 音视频设备（耳机、音箱等） */
    case ESP_BT_COD_MAJOR_DEV_PERIPHERAL:    return "Peripheral";  /* 外设（键盘、鼠标、手柄） */
    case ESP_BT_COD_MAJOR_DEV_IMAGING:       return "Imaging";     /* 成像设备（打印机、相机） */
    case ESP_BT_COD_MAJOR_DEV_WEARABLE:      return "Wearable";    /* 可穿戴设备 */
    case ESP_BT_COD_MAJOR_DEV_TOY:           return "Toy";         /* 玩具 */
    case ESP_BT_COD_MAJOR_DEV_HEALTH:        return "Health";      /* 健康设备（心率带等） */
    default:                                 return "Unknown";     /* 未知类型 */
    }
}

/*
 * 把 COD 里的"子设备类别"翻译成字符串。
 * 只有主类别是"外设"时，子类别才比较有意义（能区分键盘/鼠标/手柄）。
 * 其它主类别的子类别这里不展开，直接显示十六进制数字。
 */
static void minor_dev_str(uint32_t cod, char *buf, size_t len)
{
    if (esp_bt_gap_get_cod_major_dev(cod) != ESP_BT_COD_MAJOR_DEV_PERIPHERAL) {
        snprintf(buf, len, "0x%02x", (unsigned)esp_bt_gap_get_cod_minor_dev(cod));
        return;
    }
    switch (esp_bt_gap_get_cod_minor_dev(cod)) {
    case ESP_BT_COD_MINOR_PERIPHERAL_KEYBOARD:            snprintf(buf, len, "Keyboard");          break; /* 键盘 */
    case ESP_BT_COD_MINOR_PERIPHERAL_POINTING:            snprintf(buf, len, "Pointing");          break; /* 鼠标 */
    case ESP_BT_COD_MINOR_PERIPHERAL_COMBO:               snprintf(buf, len, "Keyb+Pointing");     break; /* 键鼠一体 */
    case ESP_BT_COD_MINOR_PERIPHERAL_JOYSTICK:            snprintf(buf, len, "Joystick");          break; /* 摇杆 */
    case ESP_BT_COD_MINOR_PERIPHERAL_GAMEPAD:             snprintf(buf, len, "Gamepad");           break; /* 手柄 */
    case ESP_BT_COD_MINOR_PERIPHERAL_REMOTE_CONTROL:      snprintf(buf, len, "Remote Ctrl");       break; /* 遥控器 */
    case ESP_BT_COD_MINOR_PERIPHERAL_SENSING_DEVICE:      snprintf(buf, len, "Sensing");           break; /* 传感设备 */
    case ESP_BT_COD_MINOR_PERIPHERAL_DIGITIZING_TABLET:   snprintf(buf, len, "Digitizing Tablet"); break; /* 数位板 */
    case ESP_BT_COD_MINOR_PERIPHERAL_CARD_READER:         snprintf(buf, len, "Card Reader");       break; /* 读卡器 */
    case ESP_BT_COD_MINOR_PERIPHERAL_DIGITAL_PAN:         snprintf(buf, len, "Digital Pen");       break; /* 数字笔 */
    case ESP_BT_COD_MINOR_PERIPHERAL_HAND_SCANNER:        snprintf(buf, len, "Hand Scanner");      break; /* 手持扫描仪 */
    case ESP_BT_COD_MINOR_PERIPHERAL_HAND_GESTURAL_INPUT: snprintf(buf, len, "Hand Gestural");     break; /* 手势输入 */
    default:                                              snprintf(buf, len, "0x%02x", (unsigned)esp_bt_gap_get_cod_minor_dev(cod));
    }
}

/*
 * 把 COD 里的"服务类别"翻译成字符串。
 * 一个设备可以同时声明多种服务，这里用 + 连接，例如 "Audio+Telephony"。
 */
static void srvc_str(uint32_t cod, char *buf, size_t len)
{
    /* 服务类别数字和名字的对照表 */
    struct { uint32_t bit; const char *name; } map[] = {
        { ESP_BT_COD_SRVC_LMTD_DISCOVER, "LimitedDiscover" },
        { ESP_BT_COD_SRVC_POSITIONING,   "Positioning"     },
        { ESP_BT_COD_SRVC_NETWORKING,    "Networking"      },
        { ESP_BT_COD_SRVC_RENDERING,     "Rendering"       },
        { ESP_BT_COD_SRVC_CAPTURING,     "Capturing"       },
        { ESP_BT_COD_SRVC_OBJ_TRANSFER,  "ObjectTransfer"  },
        { ESP_BT_COD_SRVC_AUDIO,         "Audio"           },
        { ESP_BT_COD_SRVC_TELEPHONY,     "Telephony"       },
        { ESP_BT_COD_SRVC_INFORMATION,   "Information"     },
    };
    uint32_t s = esp_bt_gap_get_cod_srvc(cod);

    buf[0] = '\0';
    int first = 1;
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        if (s & map[i].bit) {
            /* 把新名字追加到已有字符串后面，第一个不加 + */
            size_t used = strlen(buf);
            snprintf(buf + used, len - used, "%s%s", first ? "" : "+", map[i].name);
            first = 0;
        }
    }
    if (buf[0] == '\0') {
        snprintf(buf, len, "none");
    }
}

/* 把设备信息交给使用者注册的回调函数（如果注册了的话） */
static void notify_device(const bt_scan_device_t *dev)
{
    if (s_cb) {
        s_cb(dev);
    }
}

/* 把 COD 相关的几个字段从 src 拷贝到 dst（不覆盖名字/RSSI） */
static void copy_cod_fields(bt_scan_device_t *dst, const bt_scan_device_t *src)
{
    dst->cod = src->cod;
    dst->has_cod = src->has_cod;
    snprintf(dst->major, sizeof(dst->major), "%s", src->major);
    snprintf(dst->minor, sizeof(dst->minor), "%s", src->minor);
    snprintf(dst->srvc, sizeof(dst->srvc), "%s", src->srvc);
}

/*
 * 把一个设备存进列表。
 * 同地址设备已存在时做"合并"：补上之前缺的名字/COD/RSSI；
 * 不存在且列表没满时新增。
 */
static void store_device(const bt_scan_device_t *dev)
{
    if (s_dev_lock == NULL) {
        return;
    }

    xSemaphoreTake(s_dev_lock, portMAX_DELAY);

    size_t idx = s_num_devices; /* 默认追加到末尾 */
    for (size_t i = 0; i < s_num_devices; i++) {
        if (strcmp(s_devices[i].bda, dev->bda) == 0) {
            idx = i;
            break;
        }
    }

    if (idx == s_num_devices) {
        if (s_num_devices >= BT_SCAN_MAX_DEVICES) {
            xSemaphoreGive(s_dev_lock);
            return;
        }
        s_devices[idx] = *dev;
        s_num_devices++;
    } else {
        bt_scan_device_t *cur = &s_devices[idx];
        if (dev->has_name) {
            snprintf(cur->name, sizeof(cur->name), "%s", dev->name);
            cur->has_name = true;
        }
        if (dev->has_cod) {
            copy_cod_fields(cur, dev);
        }
        if (dev->has_rssi) {
            cur->rssi = dev->rssi;
            cur->has_rssi = true;
        }
        cur->is_name_report = false;
    }

    xSemaphoreGive(s_dev_lock);
}

/* 两个 6 字节地址是否相等 */
static bool bda_equal(const esp_bd_addr_t a, const esp_bd_addr_t b)
{
    return memcmp(a, b, sizeof(esp_bd_addr_t)) == 0;
}

/* 地址是否已在名字请求队列里（用于去重） */
static bool name_queue_contains(const esp_bd_addr_t bda)
{
    for (int i = 0; i < s_name_queue_count; i++) {
        int idx = (s_name_queue_head + i) % BT_SCAN_NAME_QUEUE_LEN;
        if (bda_equal(s_name_queue[idx], bda)) {
            return true;
        }
    }
    return false;
}

/* 入队一个待读名地址。队列满时丢弃（下一轮扫描还能再发现），返回是否成功 */
static bool name_queue_push(const esp_bd_addr_t bda)
{
    if (s_name_queue_count >= BT_SCAN_NAME_QUEUE_LEN) {
        return false;
    }
    int idx = (s_name_queue_head + s_name_queue_count) % BT_SCAN_NAME_QUEUE_LEN;
    memcpy(s_name_queue[idx], bda, sizeof(esp_bd_addr_t));
    s_name_queue_count++;
    return true;
}

/* 出队一个待读名地址。队列空时返回 false */
static bool name_queue_pop(esp_bd_addr_t out)
{
    if (s_name_queue_count == 0) {
        return false;
    }
    memcpy(out, s_name_queue[s_name_queue_head], sizeof(esp_bd_addr_t));
    s_name_queue_head = (s_name_queue_head + 1) % BT_SCAN_NAME_QUEUE_LEN;
    s_name_queue_count--;
    return true;
}

/*
 * 若没有名字请求在途且队列非空，出队一个地址发起读名。
 * 发起失败（理论上不会）就继续尝试下一个，避免卡死队列。
 */
static void name_request_drain(void)
{
    while (!s_name_req_pending) {
        esp_bd_addr_t bda;
        if (!name_queue_pop(bda)) {
            break; /* 队列空 */
        }
        if (esp_bt_gap_read_remote_name(bda) == ESP_OK) {
            s_name_req_pending = true;
            memcpy(s_name_inflight, bda, sizeof(esp_bd_addr_t));
            break;
        }
    }
}

/*
 * 处理"远程设备名字请求结果"事件。
 * 场景：设备没在广播数据里带名字，我们主动去问它要名字，
 * 名字回来后蓝牙底层会触发这个函数。
 */
static void on_name_result(esp_bt_gap_cb_param_t *param)
{
    /* 在途请求已结束：清标记并出队读下一台 */
    s_name_req_pending = false;
    name_request_drain();

    bt_scan_device_t dev;
    memset(&dev, 0, sizeof(dev)); /* 先把结构体全部清零，避免读到垃圾数据 */

    /* 记录这是"名字补全"通知，且只填地址和名字，其它字段保持清零 */
    bda_to_str(&param->read_rmt_name.bda, dev.bda, sizeof(dev.bda));
    dev.is_name_report = true;
    if (param->read_rmt_name.stat == ESP_BT_STATUS_SUCCESS) {
        snprintf(dev.name, sizeof(dev.name), "%s", (char *)param->read_rmt_name.rmt_name);
        dev.has_name = true;
    }
    store_device(&dev);
    notify_device(&dev);
}

/*
 * 处理"发现一个新设备"事件。这是最核心的函数：
 * 把蓝牙底层给出的原始数据（名字/COD/RSSI）整理成一个 bt_scan_device_t
 * 结构体，再通过回调通知出去。
 */
static void on_discovery_result(esp_bt_gap_cb_param_t *param)
{
    bt_scan_device_t dev;
    memset(&dev, 0, sizeof(dev));
    esp_bd_addr_t *bda = &param->disc_res.bda;
    bda_to_str(bda, dev.bda, sizeof(dev.bda));

    /* 设备的一批信息存在 prop 数组里，逐个取出需要的字段 */
    for (int i = 0; i < param->disc_res.num_prop; i++) {
        esp_bt_gap_dev_prop_t *prop = &param->disc_res.prop[i];
        switch (prop->type) {
        case ESP_BT_GAP_DEV_PROP_BDNAME: { /* 设备名字（可能没有） */
            /* 按 prop->len 显式拷贝并强制 \0 结尾，防御性避免对裸字节流做 %s 越界读取 */
            size_t copy_len = ((size_t)prop->len < sizeof(dev.name) - 1)
                                  ? (size_t)prop->len
                                  : sizeof(dev.name) - 1;
            memcpy(dev.name, prop->val, copy_len);
            dev.name[copy_len] = '\0';
            dev.has_name = true;
            break;
        }
        case ESP_BT_GAP_DEV_PROP_COD:    /* 设备类别码（一定会有） */
            dev.cod = *(uint32_t *)prop->val;
            dev.has_cod = true;
            break;
        case ESP_BT_GAP_DEV_PROP_RSSI:   /* 信号强度（通常会有） */
            dev.rssi = *(int8_t *)prop->val;
            dev.has_rssi = true;
            break;
        default:
            break;
        }
    }

    /* 拿到 COD 后，把它翻译成人能看懂的主类别/子类别/服务类别字符串 */
    if (dev.has_cod) {
        snprintf(dev.major, sizeof(dev.major), "%s", major_dev_str(dev.cod));
        minor_dev_str(dev.cod, dev.minor, sizeof(dev.minor));
        srvc_str(dev.cod, dev.srvc, sizeof(dev.srvc));
    }

    /* 先把设备存进列表，再通知使用者 */
    store_device(&dev);
    notify_device(&dev);

    /* 如果广播里没带名字，把地址排进名字请求队列，逐个串行读名，
     * 结果回来后走 on_name_result()。Bluedroid 同一时刻只支持一个读名请求，
     * 直接并发调用会失败丢弃，所以这里用 FIFO 串行化。 */
    if (!dev.has_name) {
        bool inflight = s_name_req_pending && bda_equal(s_name_inflight, *bda);
        if (!inflight && !name_queue_contains(*bda)) {
            name_queue_push(*bda);
        }
        name_request_drain();
    }
}

/*
 * 蓝牙底层的总回调。所有蓝牙事件（发现设备、名字返回、发现状态变化……）
 * 都会进到这个函数，按事件类型分发到上面的处理函数。
 */
static void bt_gap_cb(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param)
{
    switch (event) {
    case ESP_BT_GAP_DISC_STATE_CHANGED_EVT:
        /* 发现动作开始/结束的通知 */
        if (param->disc_st_chg.state == ESP_BT_GAP_DISCOVERY_STARTED) {
            ESP_LOGI(TAG, "Discovery started");
        } else if (param->disc_st_chg.state == ESP_BT_GAP_DISCOVERY_STOPPED) {
            if (s_scan_enabled) {
                /* 扫描开关还开着：一轮扫描结束，立刻再开一轮，实现持续扫描 */
                ESP_LOGI(TAG, "Discovery stopped, restarting...");
                esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 10, 0);
            } else {
                ESP_LOGI(TAG, "Discovery stopped");
            }
        }
        break;

    case ESP_BT_GAP_DISC_RES_EVT:        /* 发现一个新设备 */
        on_discovery_result(param);
        break;

    case ESP_BT_GAP_READ_REMOTE_NAME_EVT: /* 名字请求返回结果 */
        on_name_result(param);
        break;

    case ESP_BT_GAP_PIN_REQ_EVT:          /* 配对：老式设备要 PIN */
    case ESP_BT_GAP_CFM_REQ_EVT:          /* 配对：SSP 数字确认 */
    case ESP_BT_GAP_KEY_NOTIF_EVT:        /* 配对：SSP passkey 通知 */
    case ESP_BT_GAP_KEY_REQ_EVT:          /* 配对：SSP passkey 请求 */
    case ESP_BT_GAP_AUTH_CMPL_EVT:        /* 配对：认证完成 */
        /* 这些是连接/配对相关事件，转发给连接模块自动应答 */
        bt_conn_gap_event(event, param);
        break;

    default:
        break; /* 其它事件暂时不关心 */
    }
}

/*
 * 初始化模块。
 * 步骤：初始化蓝牙控制器 -> 启用控制器 -> 初始化 Bluedroid 协议栈
 *       -> 启用 Bluedroid -> 注册总回调。
 * 整个生命周期里只调用一次。
 */
esp_err_t bt_scan_init(bt_scan_cb_t cb)
{
    esp_err_t ret;

    s_cb = cb; /* 记下使用者的回调 */

    /* 设备列表的互斥锁，保护它不被蓝牙任务和 HTTP 任务同时读写 */
    s_dev_lock = xSemaphoreCreateMutex();
    if (s_dev_lock == NULL) {
        ESP_LOGE(TAG, "Create device lock failed");
        return ESP_ERR_NO_MEM;
    }

    /* 蓝牙控制器的配置，先用官方默认值，再逐层往上启动 */
    esp_bt_controller_config_t bt_cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    ret = esp_bt_controller_init(&bt_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Controller init failed: %s", esp_err_to_name(ret));
        goto cleanup;
    }

    /* 用"双模"启用控制器：经典蓝牙（连 Magic Keyboard）+ BLE（做 HID 键盘外设） */
    ret = esp_bt_controller_enable(ESP_BT_MODE_BTDM);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Controller enable failed: %s", esp_err_to_name(ret));
        goto cleanup;
    }

    ret = esp_bluedroid_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Bluedroid init failed: %s", esp_err_to_name(ret));
        goto cleanup;
    }

    ret = esp_bluedroid_enable();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Bluedroid enable failed: %s", esp_err_to_name(ret));
        goto cleanup;
    }

    /* 把 bt_gap_cb 注册成蓝牙底层的回调，之后所有蓝牙事件都会进来 */
    ret = esp_bt_gap_register_callback(bt_gap_cb);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "GAP callback register failed: %s", esp_err_to_name(ret));
        goto cleanup;
    }

    return ESP_OK;

cleanup:
    /* 初始化中途失败：对称释放已创建的互斥锁 */
    vSemaphoreDelete(s_dev_lock);
    s_dev_lock = NULL;
    return ret;
}

/*
 * 开始扫描。
 * 先把 ESP32 设置成"不可被其它设备发现/连接"（我们只是扫描者，不需要被发现），
 * 然后发起 general inquiry（扫描附近所有经典蓝牙设备）。
 */
esp_err_t bt_scan_start(void)
{
    esp_err_t ret = esp_bt_gap_set_scan_mode(ESP_BT_NON_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Set scan mode failed: %s", esp_err_to_name(ret));
    }

    /* 开始扫描前清空上一次的结果 */
    bt_scan_clear_devices();

    s_scan_enabled = true;
    ESP_LOGI(TAG, "Starting classic BT discovery...");
    /* 第二个参数 10 表示每轮扫描持续 10 * 1.28 秒 ≈ 12.8 秒 */
    ret = esp_bt_gap_start_discovery(ESP_BT_INQ_MODE_GENERAL_INQUIRY, 10, 0);
    if (ret != ESP_OK) {
        s_scan_enabled = false;
        ESP_LOGE(TAG, "Start discovery failed: %s", esp_err_to_name(ret));
    }
    return ret;
}

/* 停止当前扫描（不会再自动重启） */
esp_err_t bt_scan_stop(void)
{
    s_scan_enabled = false;
    esp_err_t ret = esp_bt_gap_cancel_discovery();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Cancel discovery failed: %s", esp_err_to_name(ret));
    }
    return ret;
}

void bt_scan_clear_devices(void)
{
    if (s_dev_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_dev_lock, portMAX_DELAY);
    memset(s_devices, 0, sizeof(s_devices));
    s_num_devices = 0;
    xSemaphoreGive(s_dev_lock);
}

size_t bt_scan_get_device_count(void)
{
    size_t n = 0;
    if (s_dev_lock == NULL) {
        return 0;
    }
    xSemaphoreTake(s_dev_lock, portMAX_DELAY);
    n = s_num_devices;
    xSemaphoreGive(s_dev_lock);
    return n;
}

esp_err_t bt_scan_get_devices(bt_scan_device_t *devs, size_t *count)
{
    if (devs == NULL || count == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_dev_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    size_t cap = (*count < BT_SCAN_MAX_DEVICES) ? *count : BT_SCAN_MAX_DEVICES;
    xSemaphoreTake(s_dev_lock, portMAX_DELAY);
    size_t n = (s_num_devices < cap) ? s_num_devices : cap;
    if (n > 0) {
        memcpy(devs, s_devices, n * sizeof(bt_scan_device_t));
    }
    xSemaphoreGive(s_dev_lock);
    *count = n;
    return ESP_OK;
}

esp_err_t bt_scan_get_device(size_t index, bt_scan_device_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_dev_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(s_dev_lock, portMAX_DELAY);
    if (index >= s_num_devices) {
        xSemaphoreGive(s_dev_lock);
        return ESP_ERR_INVALID_ARG;
    }
    *out = s_devices[index];
    xSemaphoreGive(s_dev_lock);
    return ESP_OK;
}
