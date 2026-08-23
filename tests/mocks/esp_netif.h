#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void *esp_netif_t;

static inline esp_err_t esp_netif_init(void)
{
    return ESP_OK;
}

static inline esp_netif_t *esp_netif_create_default_wifi_sta(void)
{
    return (esp_netif_t *)1;
}

#ifdef __cplusplus
}
#endif
