/* Modified 2026-12-17 for dual-input connections and synchronized BOOT switching. */
#pragma once

#include "esp_err.h"
#include "esp_event.h"
#include "esp_hid.h"
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void *esp_hidd_dev_t;

typedef enum {
    ESP_HIDD_START_EVENT = 0,
    ESP_HIDD_CONNECT_EVENT,
    ESP_HIDD_PROTOCOL_MODE_EVENT,
    ESP_HIDD_OUTPUT_EVENT,
    ESP_HIDD_DISCONNECT_EVENT,
    ESP_HIDD_STOP_EVENT,
} esp_hidd_event_t;

typedef struct {
    uint8_t protocol_mode;
} esp_hidd_protocol_mode_evt_t;

typedef struct {
    uint8_t map_index;
    uint8_t report_id;
    size_t length;
    uint8_t *data;
} esp_hidd_output_evt_t;

typedef union {
    esp_hidd_protocol_mode_evt_t protocol_mode;
    esp_hidd_output_evt_t output;
} esp_hidd_event_data_t;

static inline esp_err_t esp_hidd_dev_init(const esp_hid_device_config_t *config, esp_hid_transport_t transport, esp_event_handler_t callback, esp_hidd_dev_t **dev)
{
    (void)config; (void)transport; (void)callback;
    if (dev) {
        *dev = (esp_hidd_dev_t *)1;
    }
    return ESP_OK;
}

static inline esp_err_t esp_hidd_dev_battery_set(esp_hidd_dev_t *dev, uint8_t level)
{
    (void)dev; (void)level;
    return ESP_OK;
}

static inline esp_err_t esp_hidd_dev_input_set(esp_hidd_dev_t *dev, size_t map_index, size_t report_id, uint8_t *data, size_t length)
{
#ifdef TEST_CAPTURE_HID
    extern void test_capture_hid(size_t id, const uint8_t *data, size_t length);
    test_capture_hid(report_id, data, length);
#endif
    (void)dev; (void)map_index; (void)report_id; (void)data; (void)length;
    return ESP_OK;
}

#ifdef __cplusplus
}
#endif
