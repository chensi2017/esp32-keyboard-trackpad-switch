#pragma once

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef ESP_LOG_VERBOSE
#define ESP_LOG_VERBOSE 0
#endif

#define ESP_LOGI(tag, fmt, ...) do { if (ESP_LOG_VERBOSE) printf("[I][%s] " fmt "\n", tag, ##__VA_ARGS__); } while(0)
#define ESP_LOGW(tag, fmt, ...) do { if (ESP_LOG_VERBOSE) printf("[W][%s] " fmt "\n", tag, ##__VA_ARGS__); } while(0)
#define ESP_LOGE(tag, fmt, ...) do { if (ESP_LOG_VERBOSE) printf("[E][%s] " fmt "\n", tag, ##__VA_ARGS__); } while(0)
#define ESP_LOGD(tag, fmt, ...) do { if (ESP_LOG_VERBOSE) printf("[D][%s] " fmt "\n", tag, ##__VA_ARGS__); } while(0)
#define ESP_LOGV(tag, fmt, ...) do { if (ESP_LOG_VERBOSE) printf("[V][%s] " fmt "\n", tag, ##__VA_ARGS__); } while(0)

#ifdef __cplusplus
}
#endif
