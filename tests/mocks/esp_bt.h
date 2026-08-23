#pragma once

#include "esp_err.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint8_t esp_bd_addr_t[6];
#define ESP_BD_ADDR_LEN 6

typedef enum {
    ESP_BT_MODE_IDLE = 0x00,
    ESP_BT_MODE_BLE = 0x01,
    ESP_BT_MODE_CLASSIC_BT = 0x02,
    ESP_BT_MODE_BTDM = 0x03,
} esp_bt_mode_t;

typedef enum {
    ESP_BT_STATUS_SUCCESS = 0,
    ESP_BT_STATUS_FAIL,
    ESP_BT_STATUS_NOT_READY,
    ESP_BT_STATUS_NOMEM,
    ESP_BT_STATUS_BUSY,
    ESP_BT_STATUS_DONE,
    ESP_BT_STATUS_UNSUPPORTED,
    ESP_BT_STATUS_PARM_INVALID,
    ESP_BT_STATUS_UNHANDLED,
    ESP_BT_STATUS_AUTH_FAILURE,
    ESP_BT_STATUS_RMT_DEV_DOWN,
    ESP_BT_STATUS_AUTH_REJECTED
} esp_bt_status_t;

typedef struct {
    uint16_t controller_task_stack_size;
    uint8_t controller_task_prio;
    uint8_t hci_uart_no;
    uint32_t hci_uart_baudrate;
    uint8_t scan_duplicate_mode;
    uint8_t scan_duplicate_type;
    uint16_t normal_adv_size;
    uint16_t mesh_adv_size;
    uint16_t send_adv_reserved_size;
    uint32_t controller_debug_flag;
    uint8_t mode;
    uint8_t ble_max_conn;
    uint8_t bt_max_acl_conn;
    uint8_t bt_sco_datapath;
    bool auto_latency;
    bool bt_legacy_auth_vs_enable;
    uint8_t magic;
} esp_bt_controller_config_t;

#define BT_CONTROLLER_INIT_CONFIG_DEFAULT() { 0 }

static inline esp_err_t esp_bt_controller_init(esp_bt_controller_config_t *cfg)
{
    (void)cfg;
    return ESP_OK;
}

static inline esp_err_t esp_bt_controller_enable(esp_bt_mode_t mode)
{
    (void)mode;
    return ESP_OK;
}

#ifdef __cplusplus
}
#endif
