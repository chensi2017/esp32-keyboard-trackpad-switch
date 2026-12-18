#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_gattc_api.h"

typedef enum { BATTERY_KEYBOARD, BATTERY_POINTER, BATTERY_ROLE_COUNT } battery_role_t;
typedef enum {
    BATTERY_UNKNOWN, BATTERY_WAITING, BATTERY_READING, BATTERY_OK,
    BATTERY_UNSUPPORTED, BATTERY_ERROR, BATTERY_DISCONNECTED
} battery_state_t;
typedef struct {
    bool connected, valid, stale;
    uint8_t percent;
    battery_state_t state;
    char name[64];
    uint32_t updated_ms, age_ms;
    bool from_notification;
} battery_snapshot_t;

esp_err_t battery_monitor_init(void);
void battery_monitor_attach(battery_role_t role, const uint8_t *bda, const char *name, bool ble);
void battery_monitor_detach(battery_role_t role);
/* Called before esp_hidh's GATTC handler. Only our BAS reads/notifications are consumed. */
bool battery_monitor_gattc_event(esp_gattc_cb_event_t event, esp_gatt_if_t iface,
                                esp_ble_gattc_cb_param_t *param);
void battery_monitor_refresh(void);
void battery_monitor_snapshot(battery_role_t role, battery_snapshot_t *out);
void battery_monitor_log_status(void);
