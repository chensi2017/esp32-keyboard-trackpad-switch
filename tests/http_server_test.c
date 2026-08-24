/*
 * http_server_test.c - http_server 模块及 REST API 主机侧单元测试
 */

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "http_server.h"
#include "target_store.h"
#include "esp_http_server.h"
#include "mock_bt_stubs.h"
#include "nvs.h"

int main(void)
{
    printf("Running http_server_test...\n");

    /* =========================================================================
     * 初始化 Mock 环境与 HTTP 服务
     * ========================================================================= */
    mock_nvs_reset();
    mock_http_server_reset();
    mock_bt_reset();
    assert(target_store_init() == ESP_OK);
    assert(http_server_start() == ESP_OK);

    /* 验证所有 12 个 REST 接口路由均已注册 */
    assert(g_mock_http_handler_count == 12);

    /* =========================================================================
     * 1. POST /scan/start & POST /scan/stop
     * ========================================================================= */
    assert(mock_http_dispatch(HTTP_POST, "/scan/start", NULL, 0) == ESP_OK);
    assert(strcmp(g_mock_http_resp_type, "application/json") == 0);
    assert(strcmp(g_mock_http_resp_body, "{\"status\":\"scanning\"}") == 0);
    assert(g_mock_bt.scan_started == true);

    assert(mock_http_dispatch(HTTP_POST, "/scan/stop", NULL, 0) == ESP_OK);
    assert(strcmp(g_mock_http_resp_body, "{\"status\":\"stopped\"}") == 0);
    assert(g_mock_bt.scan_stopped == true);

    /* =========================================================================
     * 2. GET /devices
     * ========================================================================= */
    /* 2.1 空设备列表 */
    assert(mock_http_dispatch(HTTP_GET, "/devices", NULL, 0) == ESP_OK);
    assert(strcmp(g_mock_http_resp_body, "{\"count\":0,\"devices\":[]}") == 0);

    /* 2.2 带设备列表（包含普通字符、带引号/控制字符等转义验证） */
    mock_bt_add_device("4c:82:0c:1c:60:6d", "Magic \"Keyboard\"\n", "Peripheral", "Keyboard", "Audio+Telephony", -52, true);
    mock_bt_add_device("aa:bb:cc:dd:ee:ff", "", "Phone", "", "none", -70, false);

    assert(mock_http_dispatch(HTTP_GET, "/devices", NULL, 0) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"count\":2") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"bda\":\"4c:82:0c:1c:60:6d\"") != NULL);
    /* 校验 JSON 字符串转义：双引号和换行符应正确转义为 \" 和 \n */
    assert(strstr(g_mock_http_resp_body, "\"name\":\"Magic \\\"Keyboard\\\"\\n\"") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"major\":\"Peripheral\"") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"minor\":\"Keyboard\"") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"srvc\":\"Audio+Telephony\"") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"rssi\":-52") != NULL);
    /* 设备 2 无 RSSI 时不输出 rssi 字段 */
    assert(strstr(g_mock_http_resp_body, "\"bda\":\"aa:bb:cc:dd:ee:ff\"") != NULL);

    /* =========================================================================
     * 3. POST /connect & POST /disconnect
     * ========================================================================= */
    /* 3.1 标准 JSON 格式 */
    const char *conn_body_1 = "{\"bda\":\"4c:82:0c:1c:60:6d\"}";
    assert(mock_http_dispatch(HTTP_POST, "/connect", conn_body_1, strlen(conn_body_1)) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"status\":\"connecting\"") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"bda\":\"4c:82:0c:1c:60:6d\"") != NULL);
    assert(strcmp(g_mock_bt.last_connected_bda, "4c:82:0c:1c:60:6d") == 0);

    /* 3.2 容错格式：不带引号的值与多余空白 */
    const char *conn_body_2 = " { \"bda\" : 11:22:33:44:55:66 } ";
    assert(mock_http_dispatch(HTTP_POST, "/connect", conn_body_2, strlen(conn_body_2)) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"status\":\"connecting\"") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"bda\":\"11:22:33:44:55:66\"") != NULL);

    /* 3.3 容错格式：表单写法 */
    const char *conn_body_3 = "bda=22:33:44:55:66:77";
    assert(mock_http_dispatch(HTTP_POST, "/connect", conn_body_3, strlen(conn_body_3)) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"status\":\"connecting\"") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"bda\":\"22:33:44:55:66:77\"") != NULL);

    /* 3.4 异常请求体：缺少 bda、空请求体 */
    const char *conn_bad = "{\"other\":\"value\"}";
    assert(mock_http_dispatch(HTTP_POST, "/connect", conn_bad, strlen(conn_bad)) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"code\":\"missing bda\"") != NULL);

    assert(mock_http_dispatch(HTTP_POST, "/connect", NULL, 0) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"code\":\"bad_request\"") != NULL);

    /* 3.5 POST /disconnect */
    assert(mock_http_dispatch(HTTP_POST, "/disconnect", NULL, 0) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"status\":\"disconnected\"") != NULL);
    assert(g_mock_bt.disconnected_called == true);

    /* =========================================================================
     * 4. GET /status
     * ========================================================================= */
    g_mock_bt.conn_status.state = BT_CONN_STATE_CONNECTED;
    snprintf(g_mock_bt.conn_status.bda, sizeof(g_mock_bt.conn_status.bda), "4c:82:0c:1c:60:6d");
    snprintf(g_mock_bt.conn_status.name, sizeof(g_mock_bt.conn_status.name), "Magic Keyboard");
    g_mock_bt.ble_connected = true;
    snprintf(g_mock_bt.ble_peer, sizeof(g_mock_bt.ble_peer), "f8:ff:c2:11:22:33");
    g_mock_bt.battery_valid = true;
    g_mock_bt.battery_level = 85;
    g_mock_bt.battery_flags = 0x01;
    g_mock_bt.keyboard_leds = 0x02; /* Caps Lock on */
    g_mock_bt.last_disconnect_reason = 0x08;
    snprintf(g_mock_bt.last_disconnect_reason_str, sizeof(g_mock_bt.last_disconnect_reason_str), "0x08 (Connection Timeout)");
    assert(target_store_set_active_slot(1) == ESP_OK);

    assert(mock_http_dispatch(HTTP_GET, "/status", NULL, 0) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"state\":\"connected\"") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"bda\":\"4c:82:0c:1c:60:6d\"") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"name\":\"Magic Keyboard\"") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"active_slot\":1") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"ble_connected\":true") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"ble_peer\":\"f8:ff:c2:11:22:33\"") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"last_disconnect_reason\":\"0x08 (Connection Timeout)\"") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"battery_valid\":true") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"battery_level\":85") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"battery_flags\":1") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"keyboard_leds\":2") != NULL);

    /* 4.2 POST /status/reset: 清除断开原因记录 */
    assert(mock_http_dispatch(HTTP_POST, "/status/reset", NULL, 0) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"status\":\"ok\"") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"last_disconnect_reason\":\"none\"") != NULL);
    assert(g_mock_bt.last_disconnect_reason == 0);

    /* =========================================================================
     * 5. GET /slots, POST /slots/assign, POST /slots/activate, POST /slots/forget
     * ========================================================================= */
    /* 5.1 POST /slots/assign: 绑定 Slot 0 与 Slot 1 */
    const char *assign_0 = "{\"slot\":0,\"bda\":\"aa:bb:cc:dd:ee:01\",\"name\":\"Mac A\"}";
    assert(mock_http_dispatch(HTTP_POST, "/slots/assign", assign_0, strlen(assign_0)) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"status\":\"ok\"") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"slot\":0") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"name\":\"Mac A\"") != NULL);

    /* 省略 name 时自动生成默认名称 "Mac <bda>" */
    const char *assign_1_noname = "{\"slot\":1,\"bda\":\"aa:bb:cc:dd:ee:02\"}";
    assert(mock_http_dispatch(HTTP_POST, "/slots/assign", assign_1_noname, strlen(assign_1_noname)) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"name\":\"Mac aa:bb:cc:dd:ee:02\"") != NULL);

    /* 异常：非法槽位序号或缺失字段 */
    const char *assign_bad_slot = "{\"slot\":5,\"bda\":\"aa:bb:cc:dd:ee:05\"}";
    assert(mock_http_dispatch(HTTP_POST, "/slots/assign", assign_bad_slot, strlen(assign_bad_slot)) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"code\":\"invalid slot\"") != NULL);

    const char *assign_missing_bda = "{\"slot\":2,\"name\":\"Mac C\"}";
    assert(mock_http_dispatch(HTTP_POST, "/slots/assign", assign_missing_bda, strlen(assign_missing_bda)) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"code\":\"missing bda\"") != NULL);

    /* 5.2 GET /slots */
    assert(mock_http_dispatch(HTTP_GET, "/slots", NULL, 0) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"active_slot\":1") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"occupied\":true") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"name\":\"Mac A\"") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"bda\":\"aa:bb:cc:dd:ee:01\"") != NULL);

    /* 5.3 POST /slots/activate */
    /* 激活已绑定的槽位 0 */
    const char *act_0 = "{\"slot\":0}";
    assert(mock_http_dispatch(HTTP_POST, "/slots/activate", act_0, strlen(act_0)) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"active_slot\":0") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"occupied\":true") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"note\":\"target Mac should reconnect\"") != NULL);
    assert(g_mock_bt.ble_slot == 0);
    assert(g_mock_bt.ble_active_peer[0] == '\0');

    /* 激活空槽位 2（配对模式） */
    const char *act_2 = "{\"slot\":2}";
    assert(mock_http_dispatch(HTTP_POST, "/slots/activate", act_2, strlen(act_2)) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"active_slot\":2") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"occupied\":false") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"note\":\"pairing mode: connect the new Mac\"") != NULL);
    assert(g_mock_bt.ble_slot == 2);
    assert(g_mock_bt.ble_active_peer[0] == '\0');

    /* 激活不限模式 (-1) */
    const char *act_none = "{\"slot\":-1}";
    assert(mock_http_dispatch(HTTP_POST, "/slots/activate", act_none, strlen(act_none)) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"active_slot\":-1") != NULL);
    assert(g_mock_bt.ble_slot == 0);
    assert(g_mock_bt.ble_active_peer[0] == '\0');

    /* 激活非法槽位 */
    const char *act_invalid = "{\"slot\":4}";
    assert(mock_http_dispatch(HTTP_POST, "/slots/activate", act_invalid, strlen(act_invalid)) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"code\":\"invalid slot\"") != NULL);

    /* 5.4 POST /slots/forget */
    /* 设 Slot 0 为 active，然后 forget Slot 0 -> active_cleared 为 true */
    assert(mock_http_dispatch(HTTP_POST, "/slots/activate", act_0, strlen(act_0)) == ESP_OK);
    const char *forget_0 = "{\"slot\":0}";
    assert(mock_http_dispatch(HTTP_POST, "/slots/forget", forget_0, strlen(forget_0)) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"status\":\"ok\"") != NULL);
    assert(strstr(g_mock_http_resp_body, "\"active_cleared\":true") != NULL);
    assert(g_mock_bt.ble_active_peer[0] == '\0');

    /* 清空非 active 槽位 Slot 1 -> active_cleared 为 false */
    const char *forget_1 = "{\"slot\":1}";
    assert(mock_http_dispatch(HTTP_POST, "/slots/forget", forget_1, strlen(forget_1)) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"active_cleared\":false") != NULL);

    /* 5.5 POST /ble/disconnect */
    assert(mock_http_dispatch(HTTP_POST, "/ble/disconnect", NULL, 0) == ESP_OK);
    assert(strstr(g_mock_http_resp_body, "\"status\":\"disconnecting\"") != NULL);
    assert(g_mock_bt.ble_disconnected_called == true);

    printf("http_server_test: all tests passed\n");
    return 0;
}
