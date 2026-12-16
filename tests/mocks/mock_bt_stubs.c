/* Modified 2026-12-17 for dual-input connections and synchronized BOOT switching. */
#include "mock_bt_stubs.h"
#include <string.h>

mock_bt_state_t g_mock_bt;

bool ble_hid_pointer_report(const uint8_t report[7])
{
    (void)report;
    return false;
}

void mock_bt_reset(void)
{
    memset(&g_mock_bt, 0, sizeof(g_mock_bt));
    g_mock_bt.conn_status.state = BT_CONN_STATE_IDLE;
}

void mock_bt_add_device(const char *bda, const char *name, const char *major,
                        const char *minor, const char *srvc, int8_t rssi,
                        bool has_rssi)
{
    if (g_mock_bt.device_count < BT_SCAN_MAX_DEVICES) {
        bt_scan_device_t *d = &g_mock_bt.devices[g_mock_bt.device_count++];
        memset(d, 0, sizeof(*d));
        if (bda) snprintf(d->bda, sizeof(d->bda), "%s", bda);
        if (name && name[0] != '\0') {
            snprintf(d->name, sizeof(d->name), "%s", name);
            d->has_name = true;
        }
        if (major || minor || srvc) {
            d->has_cod = true;
            if (major) snprintf(d->major, sizeof(d->major), "%s", major);
            if (minor) snprintf(d->minor, sizeof(d->minor), "%s", minor);
            if (srvc) snprintf(d->srvc, sizeof(d->srvc), "%s", srvc);
        }
        if (has_rssi) {
            d->has_rssi = true;
            d->rssi = rssi;
        }
    }
}

/* bt_scan stubs */
esp_err_t bt_scan_start(void)
{
    g_mock_bt.scan_started = true;
    g_mock_bt.scan_stopped = false;
    return ESP_OK;
}

esp_err_t bt_scan_stop(void)
{
    g_mock_bt.scan_stopped = true;
    g_mock_bt.scan_started = false;
    return ESP_OK;
}

size_t bt_scan_get_device_count(void)
{
    return g_mock_bt.device_count;
}

esp_err_t bt_scan_get_device(size_t index, bt_scan_device_t *out)
{
    if (!out || index >= g_mock_bt.device_count) return ESP_ERR_INVALID_ARG;
    *out = g_mock_bt.devices[index];
    return ESP_OK;
}

esp_err_t bt_scan_get_devices(bt_scan_device_t *devs, size_t *count)
{
    if (!devs || !count) return ESP_ERR_INVALID_ARG;
    size_t to_copy = (*count < g_mock_bt.device_count) ? *count : g_mock_bt.device_count;
    memcpy(devs, g_mock_bt.devices, to_copy * sizeof(bt_scan_device_t));
    *count = to_copy;
    return ESP_OK;
}

void bt_scan_clear_devices(void)
{
    g_mock_bt.device_count = 0;
    memset(g_mock_bt.devices, 0, sizeof(g_mock_bt.devices));
}

#ifndef DISABLE_BT_CONN_MOCKS
/* bt_conn stubs */
esp_err_t bt_conn_connect(const char *bda)
{
    if (!bda || strlen(bda) < 17) return ESP_ERR_INVALID_ARG;
    snprintf(g_mock_bt.last_connected_bda, sizeof(g_mock_bt.last_connected_bda), "%s", bda);
    g_mock_bt.conn_status.state = BT_CONN_STATE_CONNECTING;
    snprintf(g_mock_bt.conn_status.bda, sizeof(g_mock_bt.conn_status.bda), "%s", bda);
    return ESP_OK;
}

esp_err_t bt_conn_disconnect(void)
{
    g_mock_bt.disconnected_called = true;
    g_mock_bt.conn_status.state = BT_CONN_STATE_DISCONNECTED;
    return ESP_OK;
}

esp_err_t bt_conn_get_status(bt_conn_status_t *status)
{
    if (!status) return ESP_ERR_INVALID_ARG;
    *status = g_mock_bt.conn_status;
    return ESP_OK;
}
#endif

/* ble_hid stubs */
esp_err_t ble_hid_disconnect(void)
{
    g_mock_bt.ble_disconnected_called = true;
    g_mock_bt.ble_connected = false;
    return ESP_OK;
}

esp_err_t ble_hid_switch_slot(uint8_t slot)
{
    g_mock_bt.ble_slot = slot;
    return ESP_OK;
}

esp_err_t ble_hid_set_active_peer(const char *bda)
{
    if (bda) {
        snprintf(g_mock_bt.ble_active_peer, sizeof(g_mock_bt.ble_active_peer), "%s", bda);
    } else {
        g_mock_bt.ble_active_peer[0] = '\0';
    }
    return ESP_OK;
}

void ble_hid_get_connected_peer(char *bda_out, size_t len)
{
    if (bda_out && len > 0) {
        snprintf(bda_out, len, "%s", g_mock_bt.ble_peer);
    }
}

bool ble_hid_is_connected(void)
{
    return g_mock_bt.ble_connected;
}

esp_err_t ble_hid_battery_update(uint8_t level, uint8_t flags)
{
    g_mock_bt.battery_level = level;
    g_mock_bt.battery_flags = flags;
    g_mock_bt.battery_valid = true;
    return ESP_OK;
}

void ble_hid_keyboard_report(const uint8_t report[BLE_HID_KEYBOARD_REPORT_LEN])
{
    (void)report;
}

bool ble_hid_get_battery(uint8_t *level_out, uint8_t *flags_out)
{
    if (level_out) *level_out = g_mock_bt.battery_level;
    if (flags_out) *flags_out = g_mock_bt.battery_flags;
    return g_mock_bt.battery_valid;
}

void ble_hid_get_keyboard_leds(uint8_t *leds_out)
{
    if (leds_out) *leds_out = g_mock_bt.keyboard_leds;
}

void ble_hid_get_disconnect_info(uint16_t *reason_code, char *reason_str_out,
                                 size_t max_len)
{
    if (reason_code) *reason_code = g_mock_bt.last_disconnect_reason;
    if (reason_str_out && max_len > 0) {
        snprintf(reason_str_out, max_len, "%s",
                 g_mock_bt.last_disconnect_reason_str[0] ? g_mock_bt.last_disconnect_reason_str : "none");
    }
}

void ble_hid_reset_disconnect_info(void)
{
    g_mock_bt.last_disconnect_reason = 0;
    g_mock_bt.last_disconnect_reason_str[0] = '\0';
}
