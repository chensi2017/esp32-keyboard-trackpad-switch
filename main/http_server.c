/*
 * http_server.c - WiFi + HTTP 控制模块的实现
 *
 * 两个部分：
 *   1. WiFi：板子作为站点（STA）连接家里的路由器，和电脑在同一个局域网。
 *      SSID/密码用 menuconfig 配置（Component config -> WiFi Control）。
 *      连上后日志会打印板子的 IP，电脑浏览器访问 http://<板子IP>。
 *   2. HTTP：使用 ESP-IDF 自带的 esp_http_server，注册五个接口：
 *        POST /scan/start    -> bt_scan_start()，返回 {"status":"scanning"}
 *        POST /scan/stop     -> bt_scan_stop()，返回 {"status":"stopped"}
 *        GET  /devices       -> 从 bt_scan 模块取出设备列表，流式输出 JSON
 *        POST /connect       -> 请求体 {"bda":"aa:bb:cc:dd:ee:ff"}，连这个设备
 *        POST /disconnect    -> 断开当前连接
 *        GET  /status        -> 返回当前连接状态
 *
 * 注意：BT 回调（蓝牙任务）会往设备列表里写数据，这里（HTTP 任务）读数据，
 *      所以读取走 bt_scan_get_devices()，内部有互斥锁保护。
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_netif_ip_addr.h"
#include "esp_http_server.h"
#include "bt_scan.h"
#include "bt_conn.h"
#include "ble_hid.h"
#include "target_store.h"
#include "http_server.h"

static const char *TAG = "httpd";

static httpd_handle_t s_httpd = NULL;

/*
 * 以 JSON 字符串形式流式输出一段文本：
 * 前后自动加双引号，内容里的引号/反斜杠/控制字符会被转义。
 * 避免一次性拼大缓冲，省内存。
 */
static void stream_json_string(httpd_req_t *req, const char *s)
{
    httpd_resp_send_chunk(req, "\"", HTTPD_RESP_USE_STRLEN);
    const unsigned char *p = (const unsigned char *)s;
    const unsigned char *run = p; /* 当前连续无需转义字符的起点 */
    while (*p) {
        const char *rep = NULL;   /* 需要转义时的替换串 */
        char esc[7];              /* \u00xx 转义临时缓冲 */
        switch (*p) {
        case '"':  rep = "\\\""; break;
        case '\\': rep = "\\\\"; break;
        case '\n': rep = "\\n";  break;
        case '\r': rep = "\\r";  break;
        case '\t': rep = "\\t";  break;
        default:
            if (*p < 0x20) {
                snprintf(esc, sizeof(esc), "\\u%04x", *p);
                rep = esc;
            }
            break;
        }
        if (rep != NULL) {
            /* 先把前面攒下的一段普通字符一次性发出去，再发转义串 */
            if (run < p) {
                httpd_resp_send_chunk(req, (const char *)run, p - run);
            }
            httpd_resp_send_chunk(req, rep, HTTPD_RESP_USE_STRLEN);
            run = p + 1;
        }
        p++;
    }
    /* 收尾：发出最后一段普通字符 */
    if (run < p) {
        httpd_resp_send_chunk(req, (const char *)run, p - run);
    }
    httpd_resp_send_chunk(req, "\"", HTTPD_RESP_USE_STRLEN);
}

/* 输出一个 JSON 字符串字段（first 表示这是对象里的第一个字段） */
static void field_str(httpd_req_t *req, const char *key, const char *val, int first)
{
    httpd_resp_send_chunk(req, first ? "\"" : ",\"", HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, key, HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, "\":", HTTPD_RESP_USE_STRLEN);
    stream_json_string(req, val);
}

/* 输出一个 JSON 整数字段 */
static void field_int(httpd_req_t *req, const char *key, int val, int first)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "%d", val);
    httpd_resp_send_chunk(req, first ? "\"" : ",\"", HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, key, HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, "\":", HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, buf, HTTPD_RESP_USE_STRLEN);
}

/* 输出一个 JSON 布尔字段（原生 true/false，不包引号） */
static void field_bool(httpd_req_t *req, const char *key, bool val, int first)
{
    httpd_resp_send_chunk(req, first ? "\"" : ",\"", HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, key, HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, val ? "\":true" : "\":false", HTTPD_RESP_USE_STRLEN);
}

/* POST /scan/start */
static esp_err_t handle_scan_start(httpd_req_t *req)
{
    esp_err_t ret = bt_scan_start();

    httpd_resp_set_type(req, "application/json");
    if (ret == ESP_OK) {
        httpd_resp_sendstr(req, "{\"status\":\"scanning\"}");
    } else {
        char body[96];
        snprintf(body, sizeof(body), "{\"status\":\"error\",\"code\":\"%s\"}", esp_err_to_name(ret));
        httpd_resp_sendstr(req, body);
    }
    return ESP_OK;
}

/* POST /scan/stop */
static esp_err_t handle_scan_stop(httpd_req_t *req)
{
    esp_err_t ret = bt_scan_stop();

    httpd_resp_set_type(req, "application/json");
    if (ret == ESP_OK) {
        httpd_resp_sendstr(req, "{\"status\":\"stopped\"}");
    } else {
        char body[96];
        snprintf(body, sizeof(body), "{\"status\":\"error\",\"code\":\"%s\"}", esp_err_to_name(ret));
        httpd_resp_sendstr(req, body);
    }
    return ESP_OK;
}

/* GET /devices */
static esp_err_t handle_devices(httpd_req_t *req)
{
    size_t count = bt_scan_get_device_count();
    char buf[32];

    httpd_resp_set_type(req, "application/json");
    httpd_resp_send_chunk(req, "{\"count\":", HTTPD_RESP_USE_STRLEN);
    snprintf(buf, sizeof(buf), "%u", (unsigned)count);
    httpd_resp_send_chunk(req, buf, HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, ",\"devices\":[", HTTPD_RESP_USE_STRLEN);

    /* 逐个取设备输出，避免在任务栈上放大数组（httpd 任务栈只有几 KB） */
    for (size_t i = 0; i < count; i++) {
        bt_scan_device_t dev;
        if (bt_scan_get_device(i, &dev) != ESP_OK) {
            break;
        }
        if (i > 0) {
            httpd_resp_send_chunk(req, ",", HTTPD_RESP_USE_STRLEN);
        }
        httpd_resp_send_chunk(req, "{", HTTPD_RESP_USE_STRLEN);

        int first = 1;
        field_str(req, "bda", dev.bda, first);       first = 0;
        field_str(req, "name", dev.has_name ? dev.name : "", first); first = 0;
        field_str(req, "major", dev.has_cod ? dev.major : "", first); first = 0;
        field_str(req, "minor", dev.has_cod ? dev.minor : "", first); first = 0;
        field_str(req, "srvc", dev.has_cod ? dev.srvc : "", first);   first = 0;
        if (dev.has_rssi) {
            field_int(req, "rssi", dev.rssi, first); first = 0;
        }

        httpd_resp_send_chunk(req, "}", HTTPD_RESP_USE_STRLEN);
    }

    httpd_resp_send_chunk(req, "]}", HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, NULL, 0); /* 结束分块响应 */
    return ESP_OK;
}

/*
 * 读取整个请求体到 buf（HTTP 服务器是流式的，需要循环 recv）。
 * body 通常很小（一个 JSON 对象），所以用一个小缓冲就够了。
 */
static esp_err_t read_request_body(httpd_req_t *req, char *buf, size_t len)
{
    int total = req->content_len;
    if (total <= 0 || (size_t)total >= len) {
        return ESP_ERR_INVALID_ARG;
    }

    int received = 0;
    while (received < total) {
        int n = httpd_req_recv(req, buf + received, total - received);
        if (n <= 0) {
            return ESP_ERR_INVALID_STATE;
        }
        received += n;
    }
    buf[received] = '\0';
    return ESP_OK;
}

/* 去掉字符串两端的空白字符 */
static void trim_ws(char *s)
{
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' ||
                       s[len - 1] == '\r' || s[len - 1] == '\n')) {
        s[--len] = '\0';
    }
    char *p = s;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        p++;
    }
    if (p != s) {
        memmove(s, p, strlen(p) + 1);
    }
}

/*
 * 从请求体里取出一个字段的值，例如：
 *   {"bda":"4c:82:0c:1c:60:6d"}   -> 取 "bda" 得到 "4c:82:0c:1c:60:6d"
 *   {"bda": 4c:82:0c:1c:60:6d}    -> 同上（值不带引号也能解析）
 *   bda=4c:82:0c:1c:60:6d         -> 同上（表单写法也能解析）
 * 这里只用简单的字符串扫描，不引入 JSON 库，够用即可。
 */
static int extract_json_field(const char *body, const char *field, char *out, size_t out_len)
{
    char key[64];
    const char *p;

    /* key 可能带引号（标准 JSON）也可能不带（容错写法），两种都试试 */
    snprintf(key, sizeof(key), "\"%s\"", field);
    p = strstr(body, key);
    if (p == NULL) {
        snprintf(key, sizeof(key), "%s", field);
        p = strstr(body, key);
    }
    if (p == NULL) {
        return -1;
    }

    /* 找 key 后面的冒号或等号（支持 JSON 键值对与表单 key=val） */
    p += strlen(key);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        p++;
    }
    if (*p != ':' && *p != '=') {
        return -1;
    }

    /* 跳过冒号或等号后面的空白 */
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        p++;
    }

    size_t i = 0;
    if (*p == '"') {
        /* 带引号的值：一直读到下一个引号 */
        p++;
        while (*p != '\0' && *p != '"' && i + 1 < out_len) {
            out[i++] = *p++;
        }
        if (*p != '"') {
            return -1;
        }
    } else {
        /* 不带引号的值：读到逗号、分号、与号、右花括号或空白为止 */
        while (*p != '\0' && *p != ',' && *p != '&' && *p != ';' && *p != '}' &&
               *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n' &&
               i + 1 < out_len) {
            out[i++] = *p++;
        }
    }
    out[i] = '\0';
    trim_ws(out);
    return (out[0] == '\0') ? -1 : 0;
}

/* POST /connect：请求体 {"bda":"aa:bb:cc:dd:ee:ff"}，让板子连这个设备 */
static esp_err_t handle_connect(httpd_req_t *req)
{
    char body[128] = { 0 };
    char bda[18] = { 0 };

    httpd_resp_set_type(req, "application/json");
    if (read_request_body(req, body, sizeof(body)) != ESP_OK) {
        httpd_resp_sendstr(req, "{\"status\":\"error\",\"code\":\"bad_request\"}");
        return ESP_OK;
    }
    if (extract_json_field(body, "bda", bda, sizeof(bda)) != 0) {
        ESP_LOGW(TAG, "connect: no bda found in body \"%s\"", body);
        httpd_resp_sendstr(req, "{\"status\":\"error\",\"code\":\"missing bda\"}");
        return ESP_OK;
    }

    esp_err_t ret = bt_conn_connect(bda);
    if (ret == ESP_OK) {
        char resp[96];
        snprintf(resp, sizeof(resp), "{\"status\":\"connecting\",\"bda\":\"%s\"}", bda);
        httpd_resp_sendstr(req, resp);
    } else if (ret == ESP_ERR_INVALID_ARG) {
        httpd_resp_sendstr(req, "{\"status\":\"error\",\"code\":\"invalid bda\"}");
    } else {
        char resp[96];
        snprintf(resp, sizeof(resp), "{\"status\":\"error\",\"code\":\"%s\"}", esp_err_to_name(ret));
        httpd_resp_sendstr(req, resp);
    }
    return ESP_OK;
}

/* POST /disconnect：断开当前连接 */
static esp_err_t handle_disconnect(httpd_req_t *req)
{
    bt_conn_disconnect();

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"status\":\"disconnected\"}");
    return ESP_OK;
}

/* GET /status：查询当前连接状态（上游经典键盘 + 下游 BLE 键盘 + 活动目标） */
static esp_err_t handle_status(httpd_req_t *req)
{
    bt_conn_status_t st;
    if (bt_conn_get_status(&st) != ESP_OK) {
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"state\":\"unknown\"}");
        return ESP_OK;
    }

    static const char *state_str[] = {
        "idle", "connecting", "connected", "disconnected"
    };
    const char *s = "unknown";
    if ((int)st.state >= 0 && (int)st.state < 4) {
        s = state_str[st.state];
    }

    int8_t active_slot = -1;
    target_store_get_active_slot(&active_slot);
    char ble_peer[18] = "";
    ble_hid_get_connected_peer(ble_peer, sizeof(ble_peer));

    uint8_t battery_level = 0;
    uint8_t battery_flags = 0;
    bool battery_valid = ble_hid_get_battery(&battery_level, &battery_flags);
    uint8_t keyboard_leds = 0;
    ble_hid_get_keyboard_leds(&keyboard_leds);

    uint16_t disc_reason = 0;
    char disc_str[64] = "none";
    ble_hid_get_disconnect_info(&disc_reason, disc_str, sizeof(disc_str));

    httpd_resp_set_type(req, "application/json");
    httpd_resp_send_chunk(req, "{", HTTPD_RESP_USE_STRLEN);
    field_str(req, "state", s, 1);
    field_str(req, "bda", st.bda, 0);
    field_str(req, "name", st.name, 0);
    field_int(req, "active_slot", (int)active_slot, 0);
    field_bool(req, "ble_connected", ble_hid_is_connected(), 0);
    field_str(req, "ble_peer", ble_peer, 0);
    field_str(req, "last_disconnect_reason", disc_str, 0);
    field_bool(req, "battery_valid", battery_valid, 0);
    field_int(req, "battery_level", (int)battery_level, 0);
    field_int(req, "battery_flags", (int)battery_flags, 0);
    field_int(req, "keyboard_leds", (int)keyboard_leds, 0);
    httpd_resp_send_chunk(req, "}", HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

/* POST /status/reset：清除并重置最近一次断开原因记录 */
static esp_err_t handle_status_reset(httpd_req_t *req)
{
    ble_hid_reset_disconnect_info();

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"status\":\"ok\",\"last_disconnect_reason\":\"none\"}");
    return ESP_OK;
}

/* POST /ble/disconnect：强制断开当前连接的 Mac（空出唯一 BLE 槽位） */
static esp_err_t handle_ble_disconnect(httpd_req_t *req)
{
    esp_err_t ret = ble_hid_disconnect();

    httpd_resp_set_type(req, "application/json");
    if (ret == ESP_OK) {
        httpd_resp_sendstr(req, "{\"status\":\"disconnecting\"}");
    } else {
        char body[96];
        snprintf(body, sizeof(body), "{\"status\":\"error\",\"code\":\"%s\"}", esp_err_to_name(ret));
        httpd_resp_sendstr(req, body);
    }
    return ESP_OK;
}

/* GET /slots：列出三个槽位 + 当前活动槽 */
static esp_err_t handle_slots(httpd_req_t *req)
{
    target_store_snapshot_t snap;
    target_store_snapshot(&snap);
    char buf[16];

    httpd_resp_set_type(req, "application/json");
    httpd_resp_send_chunk(req, "{\"active_slot\":", HTTPD_RESP_USE_STRLEN);
    snprintf(buf, sizeof(buf), "%d", snap.active_slot);
    httpd_resp_send_chunk(req, buf, HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, ",\"slots\":[", HTTPD_RESP_USE_STRLEN);
    for (int i = 0; i < TARGET_SLOT_COUNT; i++) {
        if (i > 0) {
            httpd_resp_send_chunk(req, ",", HTTPD_RESP_USE_STRLEN);
        }
        httpd_resp_send_chunk(req, "{", HTTPD_RESP_USE_STRLEN);
        field_int(req, "index", i, 1);
        field_str(req, "name", snap.slots[i].name, 0);
        field_str(req, "bda", snap.slots[i].bda, 0);
        field_bool(req, "occupied", snap.slots[i].bda[0] != '\0', 0);
        httpd_resp_send_chunk(req, "}", HTTPD_RESP_USE_STRLEN);
    }
    httpd_resp_send_chunk(req, "]}", HTTPD_RESP_USE_STRLEN);
    httpd_resp_send_chunk(req, NULL, 0);
    return ESP_OK;
}

/*
 * POST /slots/activate：切换活动槽位，请求体 {"slot":0..2} 或 {"slot":-1}（不限）
 *   - 槽位为空 → 配对模式，第一台连上的 Mac 自动绑定
 *   - 槽位已绑定 → 白名单只放行该 Mac，并断开当前其它 Mac
 */
static esp_err_t handle_slots_activate(httpd_req_t *req)
{
    char body[128] = { 0 };
    char slot_str[8] = { 0 };

    httpd_resp_set_type(req, "application/json");
    if (read_request_body(req, body, sizeof(body)) != ESP_OK) {
        httpd_resp_sendstr(req, "{\"status\":\"error\",\"code\":\"bad_request\"}");
        return ESP_OK;
    }
    if (extract_json_field(body, "slot", slot_str, sizeof(slot_str)) != 0) {
        httpd_resp_sendstr(req, "{\"status\":\"error\",\"code\":\"missing slot\"}");
        return ESP_OK;
    }
    int slot = atoi(slot_str);
    if (slot < -1 || slot >= TARGET_SLOT_COUNT) {
        httpd_resp_sendstr(req, "{\"status\":\"error\",\"code\":\"invalid slot\"}");
        return ESP_OK;
    }

    if (target_store_set_active_slot((int8_t)slot) != ESP_OK) {
        httpd_resp_sendstr(req, "{\"status\":\"error\",\"code\":\"store failed\"}");
        return ESP_OK;
    }

    /* 切换 BLE 身份到该槽位（断开当前 + 换地址），物理隔离由本机 MAC 身份保证 */
    ble_hid_switch_slot((uint8_t)(slot < 0 ? 0 : slot));
    ble_hid_set_active_peer(NULL);

    char slot_bda[TARGET_BDA_MAX] = "";
    bool occupied = false;
    if (slot >= 0) {
        occupied = target_store_get_slot_bda((uint8_t)slot, slot_bda, sizeof(slot_bda));
    }

    char resp[192];
    snprintf(resp, sizeof(resp),
             "{\"status\":\"ok\",\"active_slot\":%d,\"occupied\":%s,\"bda\":\"%s\","
             "\"note\":\"%s\"}",
             slot, occupied ? "true" : "false", slot_bda,
             occupied ? "target Mac should reconnect" : "pairing mode: connect the new Mac");
    httpd_resp_sendstr(req, resp);
    return ESP_OK;
}

/* POST /slots/assign：手动绑定一台 Mac 到指定槽位 {"slot":n,"name":"...","bda":"..."} */
static esp_err_t handle_slots_assign(httpd_req_t *req)
{
    char body[256] = { 0 };
    char bda[TARGET_BDA_MAX] = { 0 };
    char name[TARGET_NAME_MAX + 1] = { 0 };
    char slot_str[8] = { 0 };

    httpd_resp_set_type(req, "application/json");
    if (read_request_body(req, body, sizeof(body)) != ESP_OK) {
        httpd_resp_sendstr(req, "{\"status\":\"error\",\"code\":\"bad_request\"}");
        return ESP_OK;
    }
    if (extract_json_field(body, "slot", slot_str, sizeof(slot_str)) != 0) {
        httpd_resp_sendstr(req, "{\"status\":\"error\",\"code\":\"missing slot\"}");
        return ESP_OK;
    }
    int slot = atoi(slot_str);
    if (slot < 0 || slot >= TARGET_SLOT_COUNT) {
        httpd_resp_sendstr(req, "{\"status\":\"error\",\"code\":\"invalid slot\"}");
        return ESP_OK;
    }
    if (extract_json_field(body, "bda", bda, sizeof(bda)) != 0) {
        httpd_resp_sendstr(req, "{\"status\":\"error\",\"code\":\"missing bda\"}");
        return ESP_OK;
    }
    extract_json_field(body, "name", name, sizeof(name));
    if (name[0] == '\0') {
        snprintf(name, sizeof(name), "Mac %s", bda);
    }

    if (target_store_set_slot((uint8_t)slot, bda, name) != ESP_OK) {
        httpd_resp_sendstr(req, "{\"status\":\"error\",\"code\":\"store failed\"}");
        return ESP_OK;
    }
    char resp[128];
    snprintf(resp, sizeof(resp),
             "{\"status\":\"ok\",\"slot\":%d,\"bda\":\"%s\",\"name\":\"%s\"}",
             slot, bda, name);
    httpd_resp_sendstr(req, resp);
    return ESP_OK;
}

/* POST /slots/forget：清空指定槽位 {"slot":n} */
static esp_err_t handle_slots_forget(httpd_req_t *req)
{
    char body[128] = { 0 };
    char slot_str[8] = { 0 };

    httpd_resp_set_type(req, "application/json");
    if (read_request_body(req, body, sizeof(body)) != ESP_OK) {
        httpd_resp_sendstr(req, "{\"status\":\"error\",\"code\":\"bad_request\"}");
        return ESP_OK;
    }
    if (extract_json_field(body, "slot", slot_str, sizeof(slot_str)) != 0) {
        httpd_resp_sendstr(req, "{\"status\":\"error\",\"code\":\"missing slot\"}");
        return ESP_OK;
    }
    int slot = atoi(slot_str);
    if (slot < 0 || slot >= TARGET_SLOT_COUNT) {
        httpd_resp_sendstr(req, "{\"status\":\"error\",\"code\":\"invalid slot\"}");
        return ESP_OK;
    }

    bool was_active = false;
    if (target_store_clear_slot((uint8_t)slot, &was_active) != ESP_OK) {
        httpd_resp_sendstr(req, "{\"status\":\"error\",\"code\":\"store failed\"}");
        return ESP_OK;
    }
    if (was_active) {
        /* 清掉的槽位是活动槽 → 放开限制 */
        ble_hid_set_active_peer(NULL);
    }
    char resp[96];
    snprintf(resp, sizeof(resp), "{\"status\":\"ok\",\"slot\":%d,\"active_cleared\":%s}",
             slot, was_active ? "true" : "false");
    httpd_resp_sendstr(req, resp);
    return ESP_OK;
}

/* WiFi 事件回调：连上路由器后打印 IP，断线自动重连 */
static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    (void)arg;
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        ESP_LOGW(TAG, "WiFi disconnected, reconnecting...");
        esp_wifi_connect();
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        ESP_LOGI(TAG, "Connected to \"%s\", IP = " IPSTR " (open http://" IPSTR " in browser)",
                 CONFIG_WIFI_SSID,
                 IP2STR(&event->ip_info.ip), IP2STR(&event->ip_info.ip));
    }
}

/* WiFi：STA 站点模式（连路由器） */
static void wifi_init_sta(void)
{
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));

    wifi_config_t wc = { 0 };
    snprintf((char *)wc.sta.ssid, sizeof(wc.sta.ssid), "%s", CONFIG_WIFI_SSID);
    snprintf((char *)wc.sta.password, sizeof(wc.sta.password), "%s", CONFIG_WIFI_PASSWORD);

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());

    /* 开启 Wi-Fi 最小 Modem Sleep，在无 HTTP 请求时让出 2.4GHz 射频以降低对蓝牙的干扰 */
    esp_err_t ps_err = esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    if (ps_err != ESP_OK) {
        ESP_LOGW(TAG, "Set wifi ps mode failed: %s", esp_err_to_name(ps_err));
    } else {
        ESP_LOGI(TAG, "Wi-Fi Modem Sleep enabled (WIFI_PS_MIN_MODEM)");
    }
    /* 连接动作放在事件回调 WIFI_EVENT_STA_START 里做，保证时机正确 */
}

/* 启动 HTTP 服务器并注册三个接口 */
static esp_err_t start_webserver(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 4096;          /* 把任务栈调小一点，省 RAM */
    cfg.max_uri_handlers = 14;

    esp_err_t ret = httpd_start(&s_httpd, &cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed: %s", esp_err_to_name(ret));
        return ret;
    }

    httpd_uri_t uri = { 0 };
    uri.method = HTTP_POST;
    uri.handler = handle_scan_start;
    uri.uri = "/scan/start";
    httpd_register_uri_handler(s_httpd, &uri);

    uri.handler = handle_scan_stop;
    uri.uri = "/scan/stop";
    httpd_register_uri_handler(s_httpd, &uri);

    uri.method = HTTP_GET;
    uri.handler = handle_devices;
    uri.uri = "/devices";
    httpd_register_uri_handler(s_httpd, &uri);

    uri.method = HTTP_POST;
    uri.handler = handle_connect;
    uri.uri = "/connect";
    httpd_register_uri_handler(s_httpd, &uri);

    uri.handler = handle_disconnect;
    uri.uri = "/disconnect";
    httpd_register_uri_handler(s_httpd, &uri);

    uri.method = HTTP_GET;
    uri.handler = handle_status;
    uri.uri = "/status";
    httpd_register_uri_handler(s_httpd, &uri);

    uri.method = HTTP_POST;
    uri.handler = handle_status_reset;
    uri.uri = "/status/reset";
    httpd_register_uri_handler(s_httpd, &uri);

    uri.method = HTTP_GET;
    uri.handler = handle_slots;
    uri.uri = "/slots";
    httpd_register_uri_handler(s_httpd, &uri);

    uri.method = HTTP_POST;
    uri.handler = handle_slots_activate;
    uri.uri = "/slots/activate";
    httpd_register_uri_handler(s_httpd, &uri);

    uri.method = HTTP_POST;
    uri.handler = handle_slots_assign;
    uri.uri = "/slots/assign";
    httpd_register_uri_handler(s_httpd, &uri);

    uri.method = HTTP_POST;
    uri.handler = handle_slots_forget;
    uri.uri = "/slots/forget";
    httpd_register_uri_handler(s_httpd, &uri);

    uri.method = HTTP_POST;
    uri.handler = handle_ble_disconnect;
    uri.uri = "/ble/disconnect";
    httpd_register_uri_handler(s_httpd, &uri);

    ESP_LOGI(TAG, "HTTP server started");
    return ESP_OK;
}

esp_err_t http_server_start(void)
{
    /* lwIP 的 tcpip 任务在这里初始化；必须先调用，之后才能创建网络接口和 socket */
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    /* 注册 WiFi 事件回调：连上后打印 IP，断线自动重连 */
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                    &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, ESP_EVENT_ANY_ID,
                    &wifi_event_handler, NULL, NULL));

    wifi_init_sta();

    return start_webserver();
}
