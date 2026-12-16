/* Modified 2026-12-17 for dual-input connections and synchronized BOOT switching. */
#pragma once

/*
 * target_store.h - 下游 Mac 槽位存储模块（NVS 持久化，罗技式三槽模型）
 *
 * 三个固定槽位，每个槽位保存一台 Mac（BLE 地址 + 名字）。
 * 活动槽位语义：
 *   - active_slot == -1：不限制（任意 Mac 可连接配对，用于调试/手动绑定）
 *   - active_slot == n 且该槽位为空：配对模式，第一台连接并配对成功的 Mac
 *     会自动绑定到该槽位（由上层 on_ble_peer_paired 回调写入）
 *   - active_slot == n 且该槽位已绑定：只允许该 Mac 连接（白名单）
 *
 * 数据持久化在 NVS（namespace "targets"），上电自动恢复。
 * 所有读写用互斥锁保护，HTTP 任务可以安全调用。
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TARGET_SLOT_COUNT 3         /* Third slot reserved; local controls use 0/1. */
#define TARGET_BDA_MAX 18           /* "aa:bb:cc:dd:ee:ff" + \0 */
#define TARGET_NAME_MAX 32          /* 名字长度（不含 \0） */

typedef struct {
    char bda[TARGET_BDA_MAX];       /* BLE 地址，空串表示空槽位 */
    char name[TARGET_NAME_MAX + 1]; /* 可读名字 */
} target_slot_t;

/* 一次查询返回的完整快照 */
typedef struct {
    int8_t active_slot;             /* -1 = 不限制；0..2 = 活动槽位 */
    target_slot_t slots[TARGET_SLOT_COUNT];
} target_store_snapshot_t;

/*
 * 初始化存储模块（读 NVS 到内存缓存）。
 * 在其它 target_store_* 调用之前调用一次。
 */
esp_err_t target_store_init(void);

/* 拷贝当前快照（加锁），供 HTTP 输出 */
void target_store_snapshot(target_store_snapshot_t *snap);

/* 取指定槽位绑定的 Mac 地址，空槽位返回 false */
bool target_store_get_slot_bda(uint8_t slot, char *bda_out, size_t len);

/* 把一台 Mac 绑定/更新到指定槽位 */
esp_err_t target_store_set_slot(uint8_t slot, const char *bda, const char *name);

/* 清空指定槽位。was_active 非空时返回清掉的槽位是否为当前活动槽 */
esp_err_t target_store_clear_slot(uint8_t slot, bool *was_active);

/* 设置活动槽位（-1 表示不限制，0..2 表示某个槽位） */
esp_err_t target_store_set_active_slot(int8_t slot);

/* 取当前活动槽位（-1 = 不限制） */
void target_store_get_active_slot(int8_t *slot);

#ifdef __cplusplus
}
#endif
