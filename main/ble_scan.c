#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "ble_scan.h"

static const char *TAG = "ble_scan";
static bool pending;
static struct { uint8_t bda[6]; bool named; } seen[48];
static unsigned count;

esp_err_t bridge_ble_scan_start(void)
{
    static esp_ble_scan_params_t params = {
        .scan_type = BLE_SCAN_TYPE_ACTIVE,
        .own_addr_type = BLE_ADDR_TYPE_PUBLIC,
        .scan_filter_policy = BLE_SCAN_FILTER_ALLOW_ALL,
        .scan_interval = 0x50,
        .scan_window = 0x30,
        .scan_duplicate = BLE_SCAN_DUPLICATE_DISABLE,
    };
    if (pending) return ESP_ERR_INVALID_STATE;
    pending = true;
    count = 0;
    esp_err_t err = esp_ble_gap_set_scan_params(&params);
    if (err != ESP_OK) pending = false;
    return err;
}

void bridge_ble_scan_event(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param)
{
    if (event == ESP_GAP_BLE_SCAN_PARAM_SET_COMPLETE_EVT && pending) {
        if (param->scan_param_cmpl.status != ESP_BT_STATUS_SUCCESS ||
                esp_ble_gap_start_scanning(15) != ESP_OK) {
            pending = false;
            ESP_LOGE(TAG, "BLE scan could not start");
        }
    } else if (event == ESP_GAP_BLE_SCAN_STOP_COMPLETE_EVT) {
        pending = false;
    } else if (event == ESP_GAP_BLE_SCAN_START_COMPLETE_EVT) {
        ESP_LOGI(TAG, "BLE scan start status=%d", param->scan_start_cmpl.status);
        if (param->scan_start_cmpl.status != ESP_BT_STATUS_SUCCESS) pending = false;
    } else if (event == ESP_GAP_BLE_SCAN_RESULT_EVT) {
        if (param->scan_rst.search_evt == ESP_GAP_SEARCH_INQ_CMPL_EVT) {
            pending = false;
            ESP_LOGI(TAG, "BLE scan complete");
            return;
        }
        if (param->scan_rst.search_evt != ESP_GAP_SEARCH_INQ_RES_EVT) return;
        uint8_t length = 0;
        uint8_t *name = esp_ble_resolve_adv_data(param->scan_rst.ble_adv,
                                                ESP_BLE_AD_TYPE_NAME_CMPL, &length);
        if (!name) name = esp_ble_resolve_adv_data(param->scan_rst.ble_adv,
                                                   ESP_BLE_AD_TYPE_NAME_SHORT, &length);
        unsigned i;
        for (i = 0; i < count; i++)
            if (!memcmp(seen[i].bda, param->scan_rst.bda, 6)) break;
        if (i < count && (!name || seen[i].named)) return;
        if (i == count && count < 48) {
            memcpy(seen[count].bda, param->scan_rst.bda, 6);
            seen[count].named = false;
            count++;
        }
        if (i < count && name) seen[i].named = true;
        uint8_t *b = param->scan_rst.bda;
        ESP_LOGI(TAG, "BLE DEVICE %02x:%02x:%02x:%02x:%02x:%02x type=%d name=%.*s rssi=%d",
                 b[0], b[1], b[2], b[3], b[4], b[5], param->scan_rst.ble_addr_type,
                 name ? length : 1, name ? (char *)name : "?", param->scan_rst.rssi);
    }
}
