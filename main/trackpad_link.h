#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_hidh.h"
#include "esp_gap_bt_api.h"

typedef struct {
    bool enabled;
    int state; /* 0 idle, 1 connecting, 2 connected, 3 disconnected */
    char bda[18];
    uint32_t rx, tx, moves, clicks, connections;
} trackpad_link_status_t;

esp_err_t trackpad_link_init(void);
void trackpad_link_ready(void);
esp_err_t trackpad_link_connect(const char *bda);
esp_err_t trackpad_link_disable(void);
bool trackpad_link_enabled(void);
void trackpad_link_snapshot(trackpad_link_status_t *status);
void trackpad_link_switch_prepare(void);
bool trackpad_link_hid_event(esp_hidh_event_t event, esp_hidh_event_data_t *param);
bool trackpad_link_gap_event(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param);

esp_err_t trackpad_link_connect_ble(const char *bda, uint8_t type);
#ifdef ESP_PLATFORM
#include "esp_gap_ble_api.h"
bool trackpad_link_ble_gap_event(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param);
#endif
