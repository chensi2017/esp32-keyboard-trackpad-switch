#pragma once

#include "bt_scan.h"
#include "bt_conn.h"
#include "ble_hid.h"

#ifdef __cplusplus
extern "C" {
#endif

/* State variables to inspect / control mock Bluetooth state in tests */
typedef struct {
    bool scan_started;
    bool scan_stopped;
    bt_scan_device_t devices[BT_SCAN_MAX_DEVICES];
    size_t device_count;

    bt_conn_status_t conn_status;
    char last_connected_bda[18];
    bool disconnected_called;

    bool ble_connected;
    char ble_peer[18];
    char ble_active_peer[18];
    uint8_t ble_slot;
    bool ble_disconnected_called;
    uint8_t battery_level;
    uint8_t battery_flags;
    bool battery_valid;
    uint8_t keyboard_leds;
    uint16_t last_disconnect_reason;
    char last_disconnect_reason_str[64];
} mock_bt_state_t;

extern mock_bt_state_t g_mock_bt;

void mock_bt_reset(void);
void mock_bt_add_device(const char *bda, const char *name, const char *major,
                        const char *minor, const char *srvc, int8_t rssi,
                        bool has_rssi);

#ifdef __cplusplus
}
#endif
