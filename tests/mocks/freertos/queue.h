#pragma once

#include "FreeRTOS.h"
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    size_t length;
    size_t item_size;
    size_t count;
    size_t head;
    size_t tail;
    uint8_t *buffer;
} mock_queue_t;

static inline QueueHandle_t xQueueCreate(UBaseType_t uxQueueLength, UBaseType_t uxItemSize)
{
    mock_queue_t *q = (mock_queue_t *)calloc(1, sizeof(mock_queue_t));
    if (!q) return NULL;
    q->length = uxQueueLength;
    q->item_size = uxItemSize;
    q->buffer = (uint8_t *)calloc(uxQueueLength, uxItemSize);
    if (!q->buffer) {
        free(q);
        return NULL;
    }
    return (QueueHandle_t)q;
}

static inline BaseType_t xQueueOverwrite(QueueHandle_t xQueue, const void *pvItemToQueue)
{
    if (!xQueue || !pvItemToQueue) return pdFAIL;
    mock_queue_t *q = (mock_queue_t *)xQueue;
    q->head = 0;
    q->tail = 0;
    memcpy(q->buffer, pvItemToQueue, q->item_size);
    q->count = 1;
    return pdPASS;
}

static inline BaseType_t xQueueSend(QueueHandle_t xQueue, const void *pvItemToQueue, TickType_t xTicksToWait)
{
    (void)xTicksToWait;
    if (!xQueue || !pvItemToQueue) return pdFAIL;
    mock_queue_t *q = (mock_queue_t *)xQueue;
    if (q->count >= q->length) return pdFAIL;
    memcpy(q->buffer + (q->tail * q->item_size), pvItemToQueue, q->item_size);
    q->tail = (q->tail + 1) % q->length;
    q->count++;
    return pdPASS;
}

static inline BaseType_t xQueueReceive(QueueHandle_t xQueue, void *pvBuffer, TickType_t xTicksToWait)
{
    (void)xTicksToWait;
    if (!xQueue || !pvBuffer) return pdFAIL;
    mock_queue_t *q = (mock_queue_t *)xQueue;
    if (q->count == 0) return pdFALSE;
    memcpy(pvBuffer, q->buffer + (q->head * q->item_size), q->item_size);
    q->head = (q->head + 1) % q->length;
    q->count--;
    return pdTRUE;
}

static inline void xQueueReset(QueueHandle_t xQueue)
{
    if (!xQueue) return;
    mock_queue_t *q = (mock_queue_t *)xQueue;
    q->count = 0;
    q->head = 0;
    q->tail = 0;
}

static inline void vQueueDelete(QueueHandle_t xQueue)
{
    if (!xQueue) return;
    mock_queue_t *q = (mock_queue_t *)xQueue;
    free(q->buffer);
    free(q);
}

#ifdef __cplusplus
}
#endif
