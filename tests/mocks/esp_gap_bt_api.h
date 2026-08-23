#pragma once

#include "esp_err.h"
#include "esp_bt.h"
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ESP_BT_CONNECTABLE,
    ESP_BT_NON_CONNECTABLE
} esp_bt_connection_mode_t;

typedef enum {
    ESP_BT_GENERAL_DISCOVERABLE,
    ESP_BT_LIMITED_DISCOVERABLE,
    ESP_BT_NON_DISCOVERABLE
} esp_bt_discovery_mode_t;

typedef enum {
    ESP_BT_INQ_MODE_GENERAL_INQUIRY,
    ESP_BT_INQ_MODE_LIMITED_INQUIRY
} esp_bt_inq_mode_t;

typedef enum {
    ESP_BT_GAP_DISCOVERY_STOPPED,
    ESP_BT_GAP_DISCOVERY_STARTED
} esp_bt_gap_discovery_state_t;

typedef enum {
    ESP_BT_GAP_DISC_RES_EVT = 0,
    ESP_BT_GAP_DISC_STATE_CHANGED_EVT,
    ESP_BT_GAP_RMT_SRVCS_EVT,
    ESP_BT_GAP_RMT_SRVC_REC_EVT,
    ESP_BT_GAP_AUTH_CMPL_EVT,
    ESP_BT_GAP_PIN_REQ_EVT,
    ESP_BT_GAP_CFM_REQ_EVT,
    ESP_BT_GAP_KEY_NOTIF_EVT,
    ESP_BT_GAP_KEY_REQ_EVT,
    ESP_BT_GAP_READ_RSSI_DELTA_EVT,
    ESP_BT_GAP_CONFIG_EIR_DATA_EVT,
    ESP_BT_GAP_SET_AFH_CHANNELS_EVT,
    ESP_BT_GAP_READ_REMOTE_NAME_EVT,
    ESP_BT_GAP_MODE_CHG_EVT,
    ESP_BT_GAP_REMOVE_BOND_DEV_COMPLETE_EVT,
    ESP_BT_GAP_QOS_CMPL_EVT,
    ESP_BT_GAP_EVT_MAX,
} esp_bt_gap_cb_event_t;

typedef enum {
    ESP_BT_GAP_DEV_PROP_BDNAME = 1,
    ESP_BT_GAP_DEV_PROP_COD,
    ESP_BT_GAP_DEV_PROP_RSSI,
    ESP_BT_GAP_DEV_PROP_EIR,
} esp_bt_gap_dev_prop_type_t;

typedef struct {
    esp_bt_gap_dev_prop_type_t type;
    int len;
    void *val;
} esp_bt_gap_dev_prop_t;

typedef uint8_t esp_bt_pin_code_t[16];

typedef enum {
    ESP_BT_PIN_TYPE_VARIABLE = 0,
    ESP_BT_PIN_TYPE_FIXED = 1
} esp_bt_pin_type_t;

typedef enum {
    ESP_BT_SP_IOCAP_MODE = 0,
} esp_bt_sp_param_t;

typedef enum {
    ESP_BT_IO_CAP_OUT,
    ESP_BT_IO_CAP_IO,
    ESP_BT_IO_CAP_IN,
    ESP_BT_IO_CAP_NONE
} esp_bt_io_cap_t;

#define ESP_BT_GAP_MAX_BDNAME_LEN 248

/* COD constants */
#define ESP_BT_COD_MAJOR_DEV_MISC          0x00
#define ESP_BT_COD_MAJOR_DEV_COMPUTER      0x01
#define ESP_BT_COD_MAJOR_DEV_PHONE         0x02
#define ESP_BT_COD_MAJOR_DEV_LAN_NAP       0x03
#define ESP_BT_COD_MAJOR_DEV_AV            0x04
#define ESP_BT_COD_MAJOR_DEV_PERIPHERAL    0x05
#define ESP_BT_COD_MAJOR_DEV_IMAGING       0x06
#define ESP_BT_COD_MAJOR_DEV_WEARABLE      0x07
#define ESP_BT_COD_MAJOR_DEV_TOY           0x08
#define ESP_BT_COD_MAJOR_DEV_HEALTH        0x09
#define ESP_BT_COD_MAJOR_DEV_UNCLASSIFIED  0x1F

#define ESP_BT_COD_MINOR_PERIPHERAL_KEYBOARD            0x10
#define ESP_BT_COD_MINOR_PERIPHERAL_POINTING            0x20
#define ESP_BT_COD_MINOR_PERIPHERAL_COMBO               0x30
#define ESP_BT_COD_MINOR_PERIPHERAL_JOYSTICK            0x01
#define ESP_BT_COD_MINOR_PERIPHERAL_GAMEPAD             0x02
#define ESP_BT_COD_MINOR_PERIPHERAL_REMOTE_CONTROL      0x03
#define ESP_BT_COD_MINOR_PERIPHERAL_SENSING_DEVICE      0x04
#define ESP_BT_COD_MINOR_PERIPHERAL_DIGITIZING_TABLET   0x05
#define ESP_BT_COD_MINOR_PERIPHERAL_CARD_READER         0x06
#define ESP_BT_COD_MINOR_PERIPHERAL_DIGITAL_PAN         0x07
#define ESP_BT_COD_MINOR_PERIPHERAL_HAND_SCANNER        0x08
#define ESP_BT_COD_MINOR_PERIPHERAL_HAND_GESTURAL_INPUT 0x09

#define ESP_BT_COD_SRVC_LMTD_DISCOVER 0x002000
#define ESP_BT_COD_SRVC_POSITIONING   0x010000
#define ESP_BT_COD_SRVC_NETWORKING    0x020000
#define ESP_BT_COD_SRVC_RENDERING     0x040000
#define ESP_BT_COD_SRVC_CAPTURING     0x080000
#define ESP_BT_COD_SRVC_OBJ_TRANSFER  0x100000
#define ESP_BT_COD_SRVC_AUDIO         0x200000
#define ESP_BT_COD_SRVC_TELEPHONY     0x400000
#define ESP_BT_COD_SRVC_INFORMATION   0x800000

static inline uint32_t esp_bt_gap_get_cod_major_dev(uint32_t cod)
{
    return (cod >> 8) & 0x1F;
}

static inline uint32_t esp_bt_gap_get_cod_minor_dev(uint32_t cod)
{
    return (cod >> 2) & 0x3F;
}

static inline uint32_t esp_bt_gap_get_cod_srvc(uint32_t cod)
{
    return cod & 0xFFE000;
}

typedef union {
    struct disc_res_param {
        esp_bd_addr_t bda;
        int num_prop;
        esp_bt_gap_dev_prop_t *prop;
    } disc_res;

    struct disc_st_chg_param {
        esp_bt_gap_discovery_state_t state;
    } disc_st_chg;

    struct read_rmt_name_param {
        esp_bt_status_t stat;
        esp_bd_addr_t bda;
        uint8_t rmt_name[ESP_BT_GAP_MAX_BDNAME_LEN + 1];
    } read_rmt_name;

    struct pin_req_param {
        esp_bd_addr_t bda;
        bool min_16_digit;
    } pin_req;

    struct cfm_req_param {
        esp_bd_addr_t bda;
        uint32_t num_val;
    } cfm_req;

    struct key_notif_param {
        esp_bd_addr_t bda;
        uint32_t passkey;
    } key_notif;

    struct key_req_param {
        esp_bd_addr_t bda;
    } key_req;

    struct auth_cmpl_param {
        esp_bd_addr_t bda;
        esp_bt_status_t stat;
        char device_name[ESP_BT_GAP_MAX_BDNAME_LEN + 1];
    } auth_cmpl;
} esp_bt_gap_cb_param_t;

typedef void (*esp_bt_gap_cb_t)(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param);

extern esp_bt_gap_cb_t g_mock_bt_gap_cb;
extern bool g_mock_ssp_last_accept;
extern esp_bd_addr_t g_mock_ssp_last_bda;
extern bool g_mock_pin_last_accept;
extern bool g_mock_passkey_last_accept;

static inline esp_err_t esp_bt_gap_register_callback(esp_bt_gap_cb_t cb)
{
    g_mock_bt_gap_cb = cb;
    return ESP_OK;
}

static inline esp_err_t esp_bt_gap_set_scan_mode(esp_bt_connection_mode_t c_mode, esp_bt_discovery_mode_t d_mode)
{
    (void)c_mode; (void)d_mode;
    return ESP_OK;
}

static inline esp_err_t esp_bt_gap_start_discovery(esp_bt_inq_mode_t mode, uint8_t inq_len, uint8_t num_rsps)
{
    (void)mode; (void)inq_len; (void)num_rsps;
    return ESP_OK;
}

static inline esp_err_t esp_bt_gap_cancel_discovery(void)
{
    return ESP_OK;
}

static inline esp_err_t esp_bt_gap_read_remote_name(esp_bd_addr_t bda)
{
    (void)bda;
    return ESP_OK;
}

static inline esp_err_t esp_bt_gap_set_pin(esp_bt_pin_type_t pin_type, uint8_t pin_code_len, esp_bt_pin_code_t pin_code)
{
    (void)pin_type; (void)pin_code_len; (void)pin_code;
    return ESP_OK;
}

static inline esp_err_t esp_bt_gap_pin_reply(esp_bd_addr_t bda, bool accept, uint8_t pin_code_len, esp_bt_pin_code_t pin_code)
{
    (void)bda; (void)pin_code_len; (void)pin_code;
    g_mock_pin_last_accept = accept;
    return ESP_OK;
}

static inline esp_err_t esp_bt_gap_ssp_confirm_reply(esp_bd_addr_t bda, bool accept)
{
    g_mock_ssp_last_accept = accept;
    memcpy(g_mock_ssp_last_bda, bda, sizeof(esp_bd_addr_t));
    return ESP_OK;
}

static inline esp_err_t esp_bt_gap_ssp_passkey_reply(esp_bd_addr_t bda, bool accept, uint32_t passkey)
{
    (void)bda; (void)passkey;
    g_mock_passkey_last_accept = accept;
    return ESP_OK;
}

static inline esp_err_t esp_bt_gap_set_security_param(esp_bt_sp_param_t param_type, void *value, uint8_t len)
{
    (void)param_type; (void)value; (void)len;
    return ESP_OK;
}

static inline esp_err_t esp_bt_gap_set_page_timeout(uint16_t page_to)
{
    (void)page_to;
    return ESP_OK;
}

#ifdef __cplusplus
}
#endif
