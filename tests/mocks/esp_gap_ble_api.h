#pragma once

#include "esp_err.h"
#include "esp_bt.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ESP_BLE_ADV_FLAG_GEN_DISC      (0x01 << 1)
#define ESP_BLE_ADV_FLAG_BREDR_NOT_SPT (0x01 << 2)

#define ESP_HID_APPEARANCE_KEYBOARD    0x03C1

typedef enum {
    BLE_ADDR_TYPE_PUBLIC = 0x00,
    BLE_ADDR_TYPE_RANDOM = 0x01,
} esp_ble_addr_type_t;

typedef enum {
    ADV_TYPE_IND = 0x00,
} esp_ble_adv_type_t;

typedef enum {
    ADV_CHNL_ALL = 0x07,
} esp_ble_adv_channel_t;

typedef enum {
    ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY = 0x00,
} esp_ble_adv_filter_t;

typedef struct {
    bool set_scan_rsp;
    bool include_name;
    bool include_txpower;
    int min_interval;
    int max_interval;
    int appearance;
    int manufacturer_len;
    uint8_t *p_manufacturer_data;
    int service_data_len;
    uint8_t *p_service_data;
    int service_uuid_len;
    uint8_t *p_service_uuid;
    uint8_t flag;
} esp_ble_adv_data_t;

typedef struct {
    uint16_t adv_int_min;
    uint16_t adv_int_max;
    esp_ble_adv_type_t adv_type;
    esp_ble_addr_type_t own_addr_type;
    esp_ble_adv_channel_t channel_map;
    esp_ble_adv_filter_t adv_filter_policy;
} esp_ble_adv_params_t;

typedef enum {
    ESP_GAP_BLE_ADV_DATA_SET_COMPLETE_EVT = 0,
    ESP_GAP_BLE_SCAN_RSP_DATA_SET_COMPLETE_EVT,
    ESP_GAP_BLE_SCAN_PARAM_SET_COMPLETE_EVT,
    ESP_GAP_BLE_SCAN_RESULT_EVT,
    ESP_GAP_BLE_ADV_DATA_RAW_SET_COMPLETE_EVT,
    ESP_GAP_BLE_SCAN_RSP_DATA_RAW_SET_COMPLETE_EVT,
    ESP_GAP_BLE_ADV_START_COMPLETE_EVT,
    ESP_GAP_BLE_SCAN_START_COMPLETE_EVT,
    ESP_GAP_BLE_AUTH_CMPL_EVT,
    ESP_GAP_BLE_KEY_EVT,
    ESP_GAP_BLE_SEC_REQ_EVT,
    ESP_GAP_BLE_PASSKEY_NOTIF_EVT,
    ESP_GAP_BLE_PASSKEY_REQ_EVT,
    ESP_GAP_BLE_OOB_REQ_EVT,
    ESP_GAP_BLE_LOCAL_IR_EVT,
    ESP_GAP_BLE_LOCAL_ER_EVT,
    ESP_GAP_BLE_NC_REQ_EVT,
    ESP_GAP_BLE_ADV_STOP_COMPLETE_EVT,
    ESP_GAP_BLE_SCAN_STOP_COMPLETE_EVT,
    ESP_GAP_BLE_SET_STATIC_RAND_ADDR_EVT,
    ESP_GAP_BLE_UPDATE_CONN_PARAMS_EVT,
    ESP_GAP_BLE_SET_PKT_LENGTH_COMPLETE_EVT,
    ESP_GAP_BLE_SET_LOCAL_PRIVACY_COMPLETE_EVT,
    ESP_GAP_BLE_REMOVE_BOND_DEV_COMPLETE_EVT,
    ESP_GAP_BLE_CLEAR_BOND_DEV_COMPLETE_EVT,
    ESP_GAP_BLE_GET_BOND_DEV_COMPLETE_EVT,
    ESP_GAP_BLE_READ_RSSI_COMPLETE_EVT,
    ESP_GAP_BLE_UPDATE_WHITELIST_COMPLETE_EVT,
    ESP_GAP_BLE_EVT_MAX,
} esp_gap_ble_cb_event_t;

typedef enum {
    ESP_BLE_SM_PASSKEY = 0,
    ESP_BLE_SM_AUTHEN_REQ_MODE,
    ESP_BLE_SM_IOCAP_MODE,
    ESP_BLE_SM_SET_INIT_KEY,
    ESP_BLE_SM_SET_RSP_KEY,
    ESP_BLE_SM_MAX_KEY_SIZE,
    ESP_BLE_SM_MIN_KEY_SIZE,
    ESP_BLE_SM_SET_STATIC_PASSKEY,
    ESP_BLE_SM_CLEAR_STATIC_PASSKEY,
    ESP_BLE_SM_ONLY_ACCEPT_SPECIFIED_SEC_AUTH,
    ESP_BLE_SM_OOB_SUPPORT,
    ESP_BLE_APP_ENC_KEY_SIZE,
    ESP_BLE_SM_MAX_PARAM
} esp_ble_sm_param_t;

typedef enum {
    ESP_LE_AUTH_NO_BOND = 0x00,
    ESP_LE_AUTH_BOND = 0x01,
    ESP_LE_AUTH_REQ_MITM = (0x01 << 2),
    ESP_LE_AUTH_REQ_SC_ONLY = (0x01 << 3),
    ESP_LE_AUTH_REQ_SC_BOND = (ESP_LE_AUTH_BOND | ESP_LE_AUTH_REQ_SC_ONLY),
    ESP_LE_AUTH_REQ_SC_MITM = (ESP_LE_AUTH_REQ_MITM | ESP_LE_AUTH_REQ_SC_ONLY),
    ESP_LE_AUTH_REQ_SC_MITM_BOND = (ESP_LE_AUTH_REQ_MITM | ESP_LE_AUTH_REQ_SC_ONLY | ESP_LE_AUTH_BOND)
} esp_ble_auth_req_t;

typedef enum {
    ESP_IO_CAP_OUT = 0,
    ESP_IO_CAP_IO = 1,
    ESP_IO_CAP_IN = 2,
    ESP_IO_CAP_NONE = 3,
    ESP_IO_CAP_KBDISP = 4
} esp_ble_io_cap_t;

#define ESP_BLE_ENC_KEY_MASK    (1 << 0)
#define ESP_BLE_ID_KEY_MASK     (1 << 1)
#define ESP_BLE_CSR_KEY_MASK    (1 << 2)
#define ESP_BLE_LINK_KEY_MASK   (1 << 3)

typedef struct {
    esp_bd_addr_t bda;
    uint16_t min_int;
    uint16_t max_int;
    uint16_t latency;
    uint16_t timeout;
} esp_ble_conn_update_params_t;

typedef union {
    struct ble_adv_data_cmpl_evt_param {
        esp_bt_status_t status;
    } adv_data_cmpl;

    struct ble_scan_rsp_data_cmpl_evt_param {
        esp_bt_status_t status;
    } scan_rsp_data_cmpl;

    struct ble_adv_start_cmpl_evt_param {
        esp_bt_status_t status;
    } adv_start_cmpl;

    struct ble_adv_stop_cmpl_evt_param {
        esp_bt_status_t status;
    } adv_stop_cmpl;

    struct ble_set_rand_addr_cmpl_evt_param {
        esp_bt_status_t status;
    } set_rand_addr_cmpl;

    struct ble_sec_req_evt_param {
        esp_bd_addr_t bd_addr;
    } ble_req;

    struct ble_key_notif_evt_param {
        esp_bd_addr_t bd_addr;
        uint32_t passkey;
    } key_notif;

    struct ble_auth_cmpl_evt_param {
        esp_bd_addr_t bd_addr;
        bool success;
        uint8_t fail_reason;
    } auth_cmpl;

    struct ble_update_conn_params_evt_param {
        esp_bt_status_t status;
        esp_bd_addr_t bda;
        uint16_t min_int;
        uint16_t max_int;
        uint16_t latency;
        uint16_t conn_int;
        uint16_t timeout;
    } update_conn_params;

    union {
        struct ble_sec_req_evt_param ble_req;
        struct ble_key_notif_evt_param key_notif;
        struct ble_auth_cmpl_evt_param auth_cmpl;
    } ble_security;
} esp_ble_gap_cb_param_t;

typedef void (*esp_gap_ble_cb_t)(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param);

static inline esp_err_t esp_ble_gap_register_callback(esp_gap_ble_cb_t cb)
{
    (void)cb;
    return ESP_OK;
}

static inline esp_err_t esp_ble_gap_set_security_param(esp_ble_sm_param_t param_type, void *value, uint8_t len)
{
    (void)param_type; (void)value; (void)len;
    return ESP_OK;
}

static inline esp_err_t esp_ble_gap_config_adv_data(esp_ble_adv_data_t *adv_data)
{
    (void)adv_data;
    return ESP_OK;
}

static inline esp_err_t esp_ble_gap_start_advertising(esp_ble_adv_params_t *adv_params)
{
    (void)adv_params;
    return ESP_OK;
}

static inline esp_err_t esp_ble_gap_stop_advertising(void)
{
    return ESP_OK;
}

static inline esp_err_t esp_ble_gap_set_device_name(const char *name)
{
    (void)name;
    return ESP_OK;
}

static inline esp_err_t esp_ble_gap_set_rand_addr(esp_bd_addr_t rand_addr)
{
    (void)rand_addr;
    return ESP_OK;
}

static inline esp_err_t esp_ble_gap_security_rsp(esp_bd_addr_t bd_addr, bool accept)
{
    (void)bd_addr; (void)accept;
    return ESP_OK;
}

static inline esp_err_t esp_ble_confirm_reply(esp_bd_addr_t bd_addr, bool accept)
{
    (void)bd_addr; (void)accept;
    return ESP_OK;
}

static inline esp_err_t esp_ble_gap_update_conn_params(esp_ble_conn_update_params_t *params)
{
    (void)params;
    return ESP_OK;
}

#ifdef __cplusplus
}
#endif
