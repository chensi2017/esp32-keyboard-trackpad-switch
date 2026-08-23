/*
 * bt_conn_test.c - bt_conn 模块（经典蓝牙连接、GAP 配对自动应答、SSP 数字确认过滤与状态机）主机侧单元测试
 */

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "bt_conn.h"
#include "esp_gap_bt_api.h"
#include "mock_bt_stubs.h"
#include "nvs.h"

/* Mock GAP 状态记录 */
bool g_mock_ssp_last_accept = false;
esp_bd_addr_t g_mock_ssp_last_bda = {0};
bool g_mock_pin_last_accept = false;
bool g_mock_passkey_last_accept = false;
esp_bt_gap_cb_t g_mock_bt_gap_cb = NULL;

int main(void)
{
    printf("Running bt_conn_test...\n");

    mock_nvs_reset();
    mock_bt_reset();

    /* =========================================================================
     * 1. 初始化
     * ========================================================================= */
    assert(bt_conn_init() == ESP_OK);

    bt_conn_status_t status;
    assert(bt_conn_get_status(&status) == ESP_OK);
    assert(status.state == BT_CONN_STATE_IDLE);
    assert(status.bda[0] == '\0');

    /* =========================================================================
     * 2. 连接发起与参数校验 (bt_conn_connect)
     * ========================================================================= */
    /* 异常地址参数 */
    assert(bt_conn_connect(NULL) == ESP_ERR_INVALID_ARG);
    assert(bt_conn_connect("invalid_mac") == ESP_ERR_INVALID_ARG);
    assert(bt_conn_connect("11:22:33:44:55") == ESP_ERR_INVALID_ARG);
    assert(bt_conn_connect("11:22:33:44:55:66:77") == ESP_ERR_INVALID_ARG);

    /* 正常发起连接 */
    const char *target_bda = "4c:82:0c:1c:60:6d";
    assert(bt_conn_connect(target_bda) == ESP_OK);

    assert(bt_conn_get_status(&status) == ESP_OK);
    assert(status.state == BT_CONN_STATE_CONNECTING);
    assert(strcmp(status.bda, target_bda) == 0);

    /* =========================================================================
     * 3. GAP 配对事件与 SSP 确认过滤 (bt_conn_gap_event)
     * ========================================================================= */
    /*
     * 3.1 PIN 请求 (ESP_BT_GAP_PIN_REQ_EVT):
     * 自动回复 4 位固定 PIN "0000"
     */
    esp_bt_gap_cb_param_t pin_param;
    memset(&pin_param, 0, sizeof(pin_param));
    pin_param.pin_req.bda[0] = 0x4C;
    pin_param.pin_req.bda[1] = 0x82;
    pin_param.pin_req.bda[2] = 0x0C;
    pin_param.pin_req.bda[3] = 0x1C;
    pin_param.pin_req.bda[4] = 0x60;
    pin_param.pin_req.bda[5] = 0x6D;
    pin_param.pin_req.min_16_digit = false;

    g_mock_pin_last_accept = false;
    bt_conn_gap_event(ESP_BT_GAP_PIN_REQ_EVT, &pin_param);
    assert(g_mock_pin_last_accept == true);

    /*
     * 3.2 SSP 数字确认请求 (ESP_BT_GAP_CFM_REQ_EVT):
     * - 当请求设备地址与当前连接目标匹配时 -> 自动确认 accept = true
     * - 当请求来自非目标设备（如未知设备发起的抢配） -> 拒绝 accept = false
     */
    esp_bt_gap_cb_param_t cfm_param_target;
    memset(&cfm_param_target, 0, sizeof(cfm_param_target));
    cfm_param_target.cfm_req.bda[0] = 0x4C;
    cfm_param_target.cfm_req.bda[1] = 0x82;
    cfm_param_target.cfm_req.bda[2] = 0x0C;
    cfm_param_target.cfm_req.bda[3] = 0x1C;
    cfm_param_target.cfm_req.bda[4] = 0x60;
    cfm_param_target.cfm_req.bda[5] = 0x6D;
    cfm_param_target.cfm_req.num_val = 123456;

    g_mock_ssp_last_accept = false;
    bt_conn_gap_event(ESP_BT_GAP_CFM_REQ_EVT, &cfm_param_target);
    assert(g_mock_ssp_last_accept == true);

    /* 非目标设备请求 */
    esp_bt_gap_cb_param_t cfm_param_other;
    memset(&cfm_param_other, 0, sizeof(cfm_param_other));
    cfm_param_other.cfm_req.bda[0] = 0xAA;
    cfm_param_other.cfm_req.bda[1] = 0xBB;
    cfm_param_other.cfm_req.bda[2] = 0xCC;
    cfm_param_other.cfm_req.bda[3] = 0xDD;
    cfm_param_other.cfm_req.bda[4] = 0xEE;
    cfm_param_other.cfm_req.bda[5] = 0xFF;
    cfm_param_other.cfm_req.num_val = 654321;

    g_mock_ssp_last_accept = true;
    bt_conn_gap_event(ESP_BT_GAP_CFM_REQ_EVT, &cfm_param_other);
    assert(g_mock_ssp_last_accept == false);

    /*
     * 3.3 SSP Passkey 请求 (ESP_BT_GAP_KEY_REQ_EVT):
     * 本机为无屏嵌入式设备，自动拒绝
     */
    esp_bt_gap_cb_param_t key_req_param;
    memset(&key_req_param, 0, sizeof(key_req_param));
    g_mock_passkey_last_accept = true;
    bt_conn_gap_event(ESP_BT_GAP_KEY_REQ_EVT, &key_req_param);
    assert(g_mock_passkey_last_accept == false);

    /*
     * 3.4 配对完成 (ESP_BT_GAP_AUTH_CMPL_EVT):
     * 失败状态应将状态置为 DISCONNECTED
     */
    esp_bt_gap_cb_param_t auth_param_fail;
    memset(&auth_param_fail, 0, sizeof(auth_param_fail));
    auth_param_fail.auth_cmpl.stat = ESP_BT_STATUS_FAIL;
    bt_conn_gap_event(ESP_BT_GAP_AUTH_CMPL_EVT, &auth_param_fail);

    assert(bt_conn_get_status(&status) == ESP_OK);
    assert(status.state == BT_CONN_STATE_DISCONNECTED);

    /* =========================================================================
     * 4. LED 状态双写队列与写回接口 (bt_conn_keyboard_led_update)
     * ========================================================================= */
    assert(bt_conn_keyboard_led_update(0x02) == ESP_OK);
    assert(bt_conn_keyboard_led_update(0x00) == ESP_OK);

    /* =========================================================================
     * 5. 主动断开 (bt_conn_disconnect)
     * ========================================================================= */
    assert(bt_conn_disconnect() == ESP_OK);

    printf("bt_conn_test: all tests passed\n");
    return 0;
}
