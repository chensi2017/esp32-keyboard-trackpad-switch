#pragma once

#include "esp_err.h"
#include "esp_bt.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint16_t esp_gatt_if_t;
#define ESP_GATT_IF_NONE 0xff

typedef enum {
    ESP_GATT_OK = 0x0,
} esp_gatt_status_t;

typedef enum {
    ESP_GATT_CONN_UNKNOWN = 0,
    ESP_GATT_CONN_L2C_FAILURE = 1,
    ESP_GATT_CONN_TIMEOUT = 0x08,
    ESP_GATT_CONN_TERMINATE_PEER_USER = 0x13,
    ESP_GATT_CONN_TERMINATE_LOCAL_HOST = 0x16,
    ESP_GATT_CONN_FAIL_ESTABLISH = 0x3e,
    ESP_GATT_CONN_LMP_TIMEOUT = 0x22,
    ESP_GATT_CONN_CONN_CANCEL = 0x0100,
    ESP_GATT_CONN_NONE = 0x0101
} esp_gatt_conn_reason_t;

#define ESP_UUID_LEN_16  2
#define ESP_GATT_UUID_DEVICE_INFO_SVC 0x180A
#define ESP_GATT_UUID_BATTERY_SERVICE_SVC 0x180F

typedef struct {
    uint16_t len;
    union {
        uint16_t uuid16;
        uint32_t uuid32;
        uint8_t uuid128[16];
    } uuid;
} esp_bt_uuid_t;

typedef enum {
    ESP_GATTS_REG_EVT = 0,
    ESP_GATTS_READ_EVT,
    ESP_GATTS_WRITE_EVT,
    ESP_GATTS_EXEC_WRITE_EVT,
    ESP_GATTS_MTU_EVT,
    ESP_GATTS_CONF_EVT,
    ESP_GATTS_UNREG_EVT,
    ESP_GATTS_CREATE_EVT,
    ESP_GATTS_ADD_INCL_SRVC_EVT,
    ESP_GATTS_ADD_CHAR_EVT,
    ESP_GATTS_ADD_CHAR_DESCR_EVT,
    ESP_GATTS_DELETE_EVT,
    ESP_GATTS_START_EVT,
    ESP_GATTS_STOP_EVT,
    ESP_GATTS_CONNECT_EVT,
    ESP_GATTS_DISCONNECT_EVT,
    ESP_GATTS_OPEN_EVT,
    ESP_GATTS_CANCEL_OPEN_EVT,
    ESP_GATTS_CLOSE_EVT,
    ESP_GATTS_LISTEN_EVT,
    ESP_GATTS_CONGEST_EVT,
    ESP_GATTS_RESPONSE_EVT,
    ESP_GATTS_CREAT_ATTR_TAB_EVT,
    ESP_GATTS_SET_ATTR_VAL_EVT,
    ESP_GATTS_SEND_SERVICE_CHANGE_EVT,
} esp_gatts_cb_event_t;

typedef union {
    struct { uint16_t conn_id; esp_gatt_status_t status; } conf;
    struct { uint16_t conn_id; bool congested; } congest;
    struct { uint16_t conn_id, handle, len; bool is_prep; uint8_t *value; } write;
    struct gatts_connect_evt_param {
        uint16_t conn_id;
        esp_bd_addr_t remote_bda;
    } connect;

    struct gatts_disconnect_evt_param {
        uint16_t conn_id;
        esp_bd_addr_t remote_bda;
        esp_gatt_conn_reason_t reason;
    } disconnect;

    struct gatts_add_attr_tab_evt_param {
        esp_gatt_status_t status;
        esp_bt_uuid_t svc_uuid;
        uint16_t num_handle;
        uint16_t *handles;
    } add_attr_tab;
} esp_ble_gatts_cb_param_t;

typedef void (*esp_gatts_cb_t)(esp_gatts_cb_event_t event, esp_gatt_if_t gatts_if, esp_ble_gatts_cb_param_t *param);

static inline esp_err_t esp_ble_gatts_register_callback(esp_gatts_cb_t cb)
{
    (void)cb;
    return ESP_OK;
}

static inline esp_err_t esp_ble_gatts_close(esp_gatt_if_t gatts_if, uint16_t conn_id)
{
    (void)gatts_if; (void)conn_id;
    return ESP_OK;
}

static inline esp_gatt_status_t esp_ble_gatts_get_attr_value(uint16_t attr_handle, uint16_t *length, const uint8_t **value)
{
    (void)attr_handle; (void)length; (void)value;
    return ESP_GATT_OK;
}

static inline esp_err_t esp_ble_gatts_set_attr_value(uint16_t attr_handle, uint16_t length, const uint8_t *value)
{
    (void)attr_handle; (void)length; (void)value;
    return ESP_OK;
}

#ifdef __cplusplus
}
#endif
