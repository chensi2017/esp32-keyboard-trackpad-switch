#pragma once

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ESP_HID_TRANSPORT_BT,
    ESP_HID_TRANSPORT_BLE,
    ESP_HID_TRANSPORT_USB
} esp_hid_transport_t;

typedef enum {
    ESP_HID_REPORT_TYPE_INPUT = 1,
    ESP_HID_REPORT_TYPE_OUTPUT = 2,
    ESP_HID_REPORT_TYPE_FEATURE = 3,
} esp_hid_report_type_t;

typedef enum {
    ESP_HID_TRANS_GET_REPORT = 4,
} esp_hid_trans_type_t;

typedef enum {
    ESP_HID_PROTOCOL_MODE_BOOT = 0,
    ESP_HID_PROTOCOL_MODE_REPORT = 1,
} esp_hid_protocol_mode_t;

typedef struct {
    const uint8_t *data;
    size_t len;
} esp_hid_raw_report_map_t;

typedef struct {
    uint16_t vendor_id;
    uint16_t product_id;
    uint16_t version;
    const char *device_name;
    const char *manufacturer_name;
    const char *serial_number;
    esp_hid_raw_report_map_t *report_maps;
    uint8_t report_maps_len;
} esp_hid_device_config_t;

static inline const char *esp_hid_protocol_mode_str(esp_hid_protocol_mode_t mode)
{
    switch (mode) {
    case ESP_HID_PROTOCOL_MODE_BOOT: return "BOOT";
    case ESP_HID_PROTOCOL_MODE_REPORT: return "REPORT";
    default: return "UNKNOWN";
    }
}

#ifdef __cplusplus
}
#endif
