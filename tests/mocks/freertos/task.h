#pragma once

#include "FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*TaskFunction_t)(void *);
#ifdef TEST_BATTERY_CLOCK
#define portTICK_PERIOD_MS 1
static TickType_t mock_battery_ticks;
static inline TickType_t xTaskGetTickCount(void) { return mock_battery_ticks; }
#endif

static inline BaseType_t xTaskCreate(TaskFunction_t pxTaskCode,
                                     const char * const pcName,
                                     const uint32_t usStackDepth,
                                     void * const pvParameters,
                                     UBaseType_t uxPriority,
                                     TaskHandle_t * const pxCreatedTask)
{
    (void)pxTaskCode;
    (void)pcName;
    (void)usStackDepth;
    (void)pvParameters;
    (void)uxPriority;
    if (pxCreatedTask) {
        *pxCreatedTask = (TaskHandle_t)1;
    }
    return pdPASS;
}

static inline void vTaskDelay(const TickType_t xTicksToDelay)
{
    (void)xTicksToDelay;
}

static inline void vTaskDelete(TaskHandle_t xTaskToDelete)
{
    (void)xTaskToDelete;
}

#ifdef __cplusplus
}
#endif
