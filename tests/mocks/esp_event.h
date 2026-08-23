#pragma once

#include "esp_err.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef const char *esp_event_base_t;
typedef void *esp_event_handler_instance_t;
typedef void (*esp_event_handler_t)(void *event_handler_arg, esp_event_base_t event_base, int32_t event_id, void *event_data);

#define ESP_EVENT_DECLARE_BASE(id) extern const char *id
#define ESP_EVENT_DEFINE_BASE(id) const char *id = #id

#define ESP_EVENT_ANY_BASE NULL
#define ESP_EVENT_ANY_ID   -1

ESP_EVENT_DECLARE_BASE(IP_EVENT);

static inline esp_err_t esp_event_loop_create_default(void)
{
    return ESP_OK;
}

static inline esp_err_t esp_event_handler_instance_register(esp_event_base_t event_base,
                                                            int32_t event_id,
                                                            esp_event_handler_t event_handler,
                                                            void *event_handler_arg,
                                                            esp_event_handler_instance_t *instance)
{
    (void)event_base; (void)event_id; (void)event_handler; (void)event_handler_arg; (void)instance;
    return ESP_OK;
}

#ifdef __cplusplus
}
#endif
