#pragma once

#include "esp_err.h"
#include "esp_event.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

ESP_EVENT_DECLARE_BASE(WIFI_EVENT);

typedef enum {
    WIFI_EVENT_STA_START,
    WIFI_EVENT_STA_DISCONNECTED,
} wifi_event_t;

typedef enum {
    IP_EVENT_STA_GOT_IP,
} ip_event_t;

typedef enum {
    WIFI_MODE_STA = 1,
} wifi_mode_t;

typedef enum {
    WIFI_PS_NONE,
    WIFI_PS_MIN_MODEM,
    WIFI_PS_MAX_MODEM,
} wifi_ps_type_t;

typedef enum {
    WIFI_IF_STA = 0,
} wifi_interface_t;

typedef struct {
    uint8_t ssid[32];
    uint8_t password[64];
} wifi_sta_config_t;

typedef union {
    wifi_sta_config_t sta;
} wifi_config_t;

typedef struct {
    int dummy;
} wifi_init_config_t;

#define WIFI_INIT_CONFIG_DEFAULT() { 0 }

#ifndef CONFIG_WIFI_SSID
#define CONFIG_WIFI_SSID "Test-WiFi"
#endif

#ifndef CONFIG_WIFI_PASSWORD
#define CONFIG_WIFI_PASSWORD "Test-Password"
#endif

static inline esp_err_t esp_wifi_init(const wifi_init_config_t *config)
{
    (void)config;
    return ESP_OK;
}

static inline esp_err_t esp_wifi_set_mode(wifi_mode_t mode)
{
    (void)mode;
    return ESP_OK;
}

static inline esp_err_t esp_wifi_set_config(wifi_interface_t interface, wifi_config_t *conf)
{
    (void)interface; (void)conf;
    return ESP_OK;
}

static inline esp_err_t esp_wifi_start(void)
{
    return ESP_OK;
}

static inline esp_err_t esp_wifi_set_ps(wifi_ps_type_t type)
{
    (void)type;
    return ESP_OK;
}

static inline esp_err_t esp_wifi_connect(void)
{
    return ESP_OK;
}

#ifdef __cplusplus
}
#endif
