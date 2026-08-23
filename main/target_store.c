/*
 * target_store.c - 下游 Mac 槽位存储模块的实现（NVS 持久化）
 *
 * 数据布局（NVS namespace "targets"）：
 *   active     i8   活动槽位（-1..2）
 *   s<i>_bda   字符串 槽位 i 的 BLE 地址（空串=空槽）
 *   s<i>_name  字符串 槽位 i 的名字
 *
 * 内存里维护一份快照缓存，写操作同时更新缓存与 NVS。
 */

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "target_store.h"

static const char *TAG = "targets";

#define TARGET_NVS_NS "targets"

/* 内存缓存 + 保护锁 */
static SemaphoreHandle_t s_lock = NULL;
static target_store_snapshot_t s_snap;

/* 写字符串，空串则删除该键（键不存在不算错） */
static esp_err_t nvs_set_str_opt(nvs_handle_t h, const char *key, const char *val)
{
    if (val[0] == '\0') {
        esp_err_t e = nvs_erase_key(h, key);
        return (e == ESP_OK || e == ESP_ERR_NVS_NOT_FOUND) ? ESP_OK : e;
    }
    return nvs_set_str(h, key, val);
}

static esp_err_t persist_snapshot(void)
{
    nvs_handle_t h;
    esp_err_t ret = nvs_open(TARGET_NVS_NS, NVS_READWRITE, &h);
    if (ret != ESP_OK) {
        return ret;
    }
    ret = nvs_set_i8(h, "active", s_snap.active_slot);
    for (int i = 0; i < TARGET_SLOT_COUNT && ret == ESP_OK; i++) {
        char key[16];
        snprintf(key, sizeof(key), "s%d_bda", i);
        ret = nvs_set_str_opt(h, key, s_snap.slots[i].bda);
        if (ret == ESP_OK) {
            snprintf(key, sizeof(key), "s%d_name", i);
            ret = nvs_set_str_opt(h, key, s_snap.slots[i].name);
        }
    }
    nvs_commit(h);
    nvs_close(h);
    return ret;
}

esp_err_t target_store_init(void)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
        if (s_lock == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    memset(&s_snap, 0, sizeof(s_snap));
    s_snap.active_slot = -1;

    nvs_handle_t h;
    esp_err_t ret = nvs_open(TARGET_NVS_NS, NVS_READONLY, &h);
    if (ret != ESP_OK) {
        if (ret == ESP_ERR_NVS_NOT_FOUND) {
            return ESP_OK; /* 首次运行 */
        }
        return ret;
    }

    if (nvs_get_i8(h, "active", &s_snap.active_slot) != ESP_OK) {
        s_snap.active_slot = -1;
    }
    if (s_snap.active_slot < -1 || s_snap.active_slot >= TARGET_SLOT_COUNT) {
        s_snap.active_slot = -1;
    }

    for (int i = 0; i < TARGET_SLOT_COUNT; i++) {
        char key[16];
        snprintf(key, sizeof(key), "s%d_bda", i);
        size_t len = sizeof(s_snap.slots[i].bda);
        if (nvs_get_str(h, key, s_snap.slots[i].bda, &len) != ESP_OK) {
            s_snap.slots[i].bda[0] = '\0';
        }
        snprintf(key, sizeof(key), "s%d_name", i);
        len = sizeof(s_snap.slots[i].name);
        if (nvs_get_str(h, key, s_snap.slots[i].name, &len) != ESP_OK) {
            s_snap.slots[i].name[0] = '\0';
        }
    }
    nvs_close(h);
    ESP_LOGI(TAG, "loaded %d slot(s), active_slot=%d",
             TARGET_SLOT_COUNT, s_snap.active_slot);
    return ESP_OK;
}

void target_store_snapshot(target_store_snapshot_t *snap)
{
    if (snap == NULL || s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *snap = s_snap;
    xSemaphoreGive(s_lock);
}

bool target_store_get_slot_bda(uint8_t slot, char *bda_out, size_t len)
{
    if (bda_out == NULL || len == 0 || slot >= TARGET_SLOT_COUNT || s_lock == NULL) {
        return false;
    }
    bool occupied;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    occupied = s_snap.slots[slot].bda[0] != '\0';
    snprintf(bda_out, len, "%s", s_snap.slots[slot].bda);
    xSemaphoreGive(s_lock);
    return occupied;
}

esp_err_t target_store_set_slot(uint8_t slot, const char *bda, const char *name)
{
    if (bda == NULL || name == NULL || slot >= TARGET_SLOT_COUNT || s_lock == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    snprintf(s_snap.slots[slot].bda, sizeof(s_snap.slots[slot].bda), "%s", bda);
    snprintf(s_snap.slots[slot].name, sizeof(s_snap.slots[slot].name), "%s", name);
    esp_err_t ret = persist_snapshot();
    xSemaphoreGive(s_lock);
    return ret;
}

esp_err_t target_store_clear_slot(uint8_t slot, bool *was_active)
{
    if (slot >= TARGET_SLOT_COUNT || s_lock == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t ret = ESP_OK;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool active = (s_snap.active_slot == (int8_t)slot);
    memset(&s_snap.slots[slot], 0, sizeof(s_snap.slots[slot]));
    if (active) {
        s_snap.active_slot = -1; /* 清掉活动槽就放开限制 */
    }
    ret = persist_snapshot();
    if (was_active) {
        *was_active = active;
    }
    xSemaphoreGive(s_lock);
    return ret;
}

esp_err_t target_store_set_active_slot(int8_t slot)
{
    if (slot < -1 || slot >= TARGET_SLOT_COUNT || s_lock == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t ret = ESP_OK;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_snap.active_slot = slot;
    ret = persist_snapshot();
    xSemaphoreGive(s_lock);
    return ret;
}

void target_store_get_active_slot(int8_t *slot)
{
    if (slot == NULL || s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *slot = s_snap.active_slot;
    xSemaphoreGive(s_lock);
}
