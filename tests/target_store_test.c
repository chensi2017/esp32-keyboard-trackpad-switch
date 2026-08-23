/*
 * target_store_test.c - target_store 模块主机侧单元测试
 */

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "target_store.h"
#include "nvs.h"

int main(void)
{
    printf("Running target_store_test...\n");

    /* =========================================================================
     * 1. 首次上电（NVS 为空）：初始化应成功，默认 active_slot 为 -1，槽位全空
     * ========================================================================= */
    mock_nvs_reset();
    assert(target_store_init() == ESP_OK);

    target_store_snapshot_t snap;
    target_store_snapshot(&snap);
    assert(snap.active_slot == -1);
    for (int i = 0; i < TARGET_SLOT_COUNT; i++) {
        assert(snap.slots[i].bda[0] == '\0');
        assert(snap.slots[i].name[0] == '\0');
    }

    int8_t active = 99;
    target_store_get_active_slot(&active);
    assert(active == -1);

    /* =========================================================================
     * 2. 查询槽位 BDA 测试 (target_store_get_slot_bda)
     * ========================================================================= */
    char bda_buf[TARGET_BDA_MAX] = {0};
    /* 空槽位返回 false */
    assert(!target_store_get_slot_bda(0, bda_buf, sizeof(bda_buf)));
    assert(bda_buf[0] == '\0');

    /* 边界与异常参数校验 */
    assert(!target_store_get_slot_bda(TARGET_SLOT_COUNT, bda_buf, sizeof(bda_buf)));
    assert(!target_store_get_slot_bda(0, NULL, sizeof(bda_buf)));
    assert(!target_store_get_slot_bda(0, bda_buf, 0));

    /* =========================================================================
     * 3. 槽位绑定与更新测试 (target_store_set_slot)
     * ========================================================================= */
    /* 正常绑定 Slot 0 */
    assert(target_store_set_slot(0, "aa:bb:cc:dd:ee:01", "MacBook Pro") == ESP_OK);
    memset(bda_buf, 0, sizeof(bda_buf));
    assert(target_store_get_slot_bda(0, bda_buf, sizeof(bda_buf)));
    assert(strcmp(bda_buf, "aa:bb:cc:dd:ee:01") == 0);

    /* 绑定 Slot 1 和 Slot 2 */
    assert(target_store_set_slot(1, "aa:bb:cc:dd:ee:02", "Mac Studio") == ESP_OK);
    assert(target_store_set_slot(2, "aa:bb:cc:dd:ee:03", "Mac mini") == ESP_OK);

    /* 验证快照 */
    target_store_snapshot(&snap);
    assert(strcmp(snap.slots[0].bda, "aa:bb:cc:dd:ee:01") == 0);
    assert(strcmp(snap.slots[0].name, "MacBook Pro") == 0);
    assert(strcmp(snap.slots[1].bda, "aa:bb:cc:dd:ee:02") == 0);
    assert(strcmp(snap.slots[1].name, "Mac Studio") == 0);
    assert(strcmp(snap.slots[2].bda, "aa:bb:cc:dd:ee:03") == 0);
    assert(strcmp(snap.slots[2].name, "Mac mini") == 0);

    /* 覆盖更新已存在的槽位 */
    assert(target_store_set_slot(1, "aa:bb:cc:dd:ee:02", "Mac Studio M2") == ESP_OK);
    target_store_snapshot(&snap);
    assert(strcmp(snap.slots[1].name, "Mac Studio M2") == 0);

    /* 异常参数：非法槽位号、空指针 */
    assert(target_store_set_slot(3, "aa:bb:cc:dd:ee:04", "Invalid") == ESP_ERR_INVALID_ARG);
    assert(target_store_set_slot(0, NULL, "Name") == ESP_ERR_INVALID_ARG);
    assert(target_store_set_slot(0, "aa:bb:cc:dd:ee:01", NULL) == ESP_ERR_INVALID_ARG);

    /* =========================================================================
     * 4. 活动槽位切换测试 (target_store_set_active_slot)
     * ========================================================================= */
    /* 切换到 Slot 1 */
    assert(target_store_set_active_slot(1) == ESP_OK);
    target_store_get_active_slot(&active);
    assert(active == 1);

    /* 切换回不限制 (-1) */
    assert(target_store_set_active_slot(-1) == ESP_OK);
    target_store_get_active_slot(&active);
    assert(active == -1);

    /* 切换到 Slot 2 */
    assert(target_store_set_active_slot(2) == ESP_OK);
    target_store_get_active_slot(&active);
    assert(active == 2);

    /* 异常参数：超出范围的值 */
    assert(target_store_set_active_slot(-2) == ESP_ERR_INVALID_ARG);
    assert(target_store_set_active_slot(3) == ESP_ERR_INVALID_ARG);
    assert(target_store_set_active_slot(100) == ESP_ERR_INVALID_ARG);
    /* 失败时不改变原状态 */
    target_store_get_active_slot(&active);
    assert(active == 2);

    /* =========================================================================
     * 5. 槽位清空测试 (target_store_clear_slot)
     * ========================================================================= */
    bool was_active = false;
    /* 清空非活动槽位 Slot 0 (当前 active 是 2) -> was_active 应为 false, active 保持 2 */
    assert(target_store_clear_slot(0, &was_active) == ESP_OK);
    assert(was_active == false);
    target_store_get_active_slot(&active);
    assert(active == 2);
    assert(!target_store_get_slot_bda(0, bda_buf, sizeof(bda_buf)));

    /* 清空当前活动槽位 Slot 2 -> was_active 应为 true, active 自动回退为 -1 */
    assert(target_store_clear_slot(2, &was_active) == ESP_OK);
    assert(was_active == true);
    target_store_get_active_slot(&active);
    assert(active == -1);
    assert(!target_store_get_slot_bda(2, bda_buf, sizeof(bda_buf)));

    /* 异常参数：非法槽位 */
    assert(target_store_clear_slot(3, &was_active) == ESP_ERR_INVALID_ARG);

    /* =========================================================================
     * 6. NVS 恢复与数据持久化模拟 (模拟设备重启)
     * ========================================================================= */
    /* 先在当前系统设置 Slot 0 和 Slot 1，激活 Slot 1 */
    assert(target_store_set_slot(0, "11:22:33:44:55:66", "iMac") == ESP_OK);
    assert(target_store_set_slot(1, "22:33:44:55:66:77", "MacBook Air") == ESP_OK);
    assert(target_store_set_active_slot(1) == ESP_OK);

    /* 重新 init (不 reset mock_nvs，模拟开机从 flash 读入缓存) */
    assert(target_store_init() == ESP_OK);
    target_store_snapshot(&snap);
    assert(snap.active_slot == 1);
    assert(strcmp(snap.slots[0].bda, "11:22:33:44:55:66") == 0);
    assert(strcmp(snap.slots[0].name, "iMac") == 0);
    assert(strcmp(snap.slots[1].bda, "22:33:44:55:66:77") == 0);
    assert(strcmp(snap.slots[1].name, "MacBook Air") == 0);
    assert(snap.slots[2].bda[0] == '\0');

    /* =========================================================================
     * 7. NVS 脏数据容错测试：NVS 中 active_slot 损坏为越界值
     * ========================================================================= */
    mock_nvs_set_entry_i8("targets", "active", 99);
    assert(target_store_init() == ESP_OK);
    target_store_get_active_slot(&active);
    assert(active == -1); /* 自动修复为 -1 */

    mock_nvs_set_entry_i8("targets", "active", -5);
    assert(target_store_init() == ESP_OK);
    target_store_get_active_slot(&active);
    assert(active == -1);

    printf("target_store_test: all tests passed\n");
    return 0;
}
