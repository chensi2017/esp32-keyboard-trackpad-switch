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

typedef void *esp_hidh_dev_t;

static inline uint16_t esp_hidh_dev_vendor_id_get(esp_hidh_dev_t *dev)
{ (void)dev; return 0x004c; }
static inline uint16_t esp_hidh_dev_product_id_get(esp_hidh_dev_t *dev)
{
#ifdef TEST_MULTI_DEVICE
    if ((uintptr_t)dev == 1) return 0x0265;
#endif
    (void)dev; return 0x0320;
}

typedef enum {
    ESP_HIDH_START_EVENT = 0,
    ESP_HIDH_OPEN_EVENT,
    ESP_HIDH_INPUT_EVENT,
    ESP_HIDH_FEATURE_EVENT,
    ESP_HIDH_CLOSE_EVENT,
    ESP_HIDH_STOP_EVENT,
} esp_hidh_event_t;

typedef struct {
    esp_event_handler_t callback;
    size_t event_stack_size;
    void *callback_arg;
} esp_hidh_config_t;

typedef struct {
    esp_err_t status;
    esp_hidh_dev_t *dev;
} esp_hidh_open_evt_t;

typedef struct {
    esp_err_t status;
    esp_hidh_dev_t *dev;
} esp_hidh_close_evt_t;

typedef struct {
    esp_err_t status;
} esp_hidh_start_evt_t;

typedef struct {
    esp_hidh_dev_t *dev;
    uint8_t map_index;
    uint8_t report_id;
    uint8_t trans_type;
    esp_err_t status;
    size_t length;
    uint8_t *data;
} esp_hidh_feature_evt_t;

typedef struct {
    esp_hidh_dev_t *dev;
    uint8_t map_index;
    uint8_t report_id;
    size_t length;
    uint8_t *data;
} esp_hidh_input_evt_t;

typedef union {
    esp_hidh_start_evt_t start;
    esp_hidh_open_evt_t open;
    esp_hidh_close_evt_t close;
    esp_hidh_input_evt_t input;
    esp_hidh_feature_evt_t feature;
} esp_hidh_event_data_t;

static inline esp_err_t esp_hidh_init(const esp_hidh_config_t *config)
{
    if (config && config->callback) {
        esp_hidh_event_data_t ed;
        ed.start.status = ESP_OK;
        config->callback(config->callback_arg, NULL, ESP_HIDH_START_EVENT, &ed);
    }
    return ESP_OK;
}

static inline esp_hidh_dev_t *esp_hidh_dev_open(uint8_t *bda, esp_hid_transport_t transport, uint8_t ca)
{
    (void)bda; (void)transport; (void)ca;
    return (esp_hidh_dev_t *)1;
}

static inline esp_err_t esp_hidh_dev_close(esp_hidh_dev_t *dev)
{
    (void)dev;
    return ESP_OK;
}

static inline const uint8_t *esp_hidh_dev_bda_get(esp_hidh_dev_t *dev)
{
#ifdef TEST_MULTI_DEVICE
    static uint8_t keyboard_bda[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
    if ((uintptr_t)dev == 2) return keyboard_bda;
#endif
    (void)dev;
    static uint8_t mock_bda[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    return mock_bda;
}

static inline const char *esp_hidh_dev_name_get(esp_hidh_dev_t *dev)
{
    (void)dev;
    return "Mock Magic Keyboard";
}

static inline esp_err_t esp_hidh_dev_output_set(esp_hidh_dev_t *dev, size_t map_index, size_t report_id, uint8_t *data, size_t length)
{
    (void)dev; (void)map_index; (void)report_id; (void)data; (void)length;
    return ESP_OK;
}

static inline esp_err_t esp_hidh_dev_get_report(esp_hidh_dev_t *dev, size_t map_index, size_t report_id, esp_hid_report_type_t report_type, size_t length)
{
    (void)dev; (void)map_index; (void)report_id; (void)report_type; (void)length;
    return ESP_OK;
}

#ifdef __cplusplus
}
#endif
