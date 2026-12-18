#pragma once
#include "esp_gatts_api.h"
#define ESP_GATT_UUID_BATTERY_LEVEL 0x2a19
#define ESP_GATT_AUTH_REQ_NO_MITM 0
typedef enum {ESP_GATTC_OPEN_EVT,ESP_GATTC_CLOSE_EVT,ESP_GATTC_READ_CHAR_EVT,ESP_GATTC_NOTIFY_EVT} esp_gattc_cb_event_t;
typedef union {
 struct {esp_gatt_status_t status;uint16_t conn_id;esp_bd_addr_t remote_bda;} open;
 struct {uint16_t conn_id;esp_bd_addr_t remote_bda;} close;
 struct {esp_gatt_status_t status;uint16_t conn_id,handle,value_len;uint8_t *value;} read;
 struct {uint16_t conn_id,handle,value_len;uint8_t *value;} notify;
} esp_ble_gattc_cb_param_t;
typedef struct {uint16_t start_handle,end_handle;} esp_gattc_service_elem_t;
typedef struct {uint16_t char_handle;} esp_gattc_char_elem_t;
static unsigned mock_reads;static uint16_t mock_read_conn;
static inline esp_gatt_status_t esp_ble_gattc_get_service(esp_gatt_if_t f,uint16_t c,esp_bt_uuid_t *u,esp_gattc_service_elem_t *s,uint16_t *n,uint16_t o)
{(void)f;(void)u;(void)o;*n=c==3?0:1;s->start_handle=1;s->end_handle=30;return ESP_GATT_OK;}
static inline esp_gatt_status_t esp_ble_gattc_get_char_by_uuid(esp_gatt_if_t f,uint16_t c,uint16_t a,uint16_t b,esp_bt_uuid_t u,esp_gattc_char_elem_t *v,uint16_t *n)
{(void)f;(void)a;(void)b;(void)u;*n=1;v->char_handle=c==1?17:19;return ESP_GATT_OK;}
static inline esp_err_t esp_ble_gattc_read_char(esp_gatt_if_t f,uint16_t c,uint16_t h,int a)
{(void)f;(void)h;(void)a;mock_reads++;mock_read_conn=c;return ESP_OK;}
