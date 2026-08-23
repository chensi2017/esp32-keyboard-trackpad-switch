#pragma once

#include "esp_gatts_api.h"

#ifdef __cplusplus
extern "C" {
#endif

static inline void esp_hidd_gatts_event_handler(esp_gatts_cb_event_t event, esp_gatt_if_t gatts_if, esp_ble_gatts_cb_param_t *param)
{
    (void)event; (void)gatts_if; (void)param;
}

#ifdef __cplusplus
}
#endif
