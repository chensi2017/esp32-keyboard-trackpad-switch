#pragma once

#include "FreeRTOS.h"
#include <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Simple mock mutex for single-threaded host tests */
typedef struct {
    int locked;
} mock_semaphore_t;

static inline SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
    mock_semaphore_t *sem = (mock_semaphore_t *)calloc(1, sizeof(mock_semaphore_t));
    return (SemaphoreHandle_t)sem;
}

static inline BaseType_t xSemaphoreTake(SemaphoreHandle_t xSemaphore, TickType_t xBlockTime)
{
    (void)xBlockTime;
    if (xSemaphore == NULL) return pdFAIL;
    mock_semaphore_t *sem = (mock_semaphore_t *)xSemaphore;
    if (sem->locked && xBlockTime == 0) return pdFALSE;
    sem->locked = 1;
    return pdTRUE;
}

static inline BaseType_t xSemaphoreGive(SemaphoreHandle_t xSemaphore)
{
    if (xSemaphore == NULL) return pdFAIL;
    mock_semaphore_t *sem = (mock_semaphore_t *)xSemaphore;
    sem->locked = 0;
    return pdTRUE;
}

static inline void vSemaphoreDelete(SemaphoreHandle_t xSemaphore)
{
    if (xSemaphore != NULL) {
        free(xSemaphore);
    }
}

#ifdef __cplusplus
}
#endif
