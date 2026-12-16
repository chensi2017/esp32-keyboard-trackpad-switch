#pragma once
#include "esp_err.h"
#include "esp_gap_ble_api.h"
esp_err_t bridge_ble_scan_start(void);
void bridge_ble_scan_event(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param);
