#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

static const uint8_t g_mock_base_mac[6] = {0x4c, 0x82, 0x0c, 0x1c, 0x60, 0x6d};

static inline const uint8_t *esp_bt_dev_get_address(void)
{
    return g_mock_base_mac;
}

#ifdef __cplusplus
}
#endif
