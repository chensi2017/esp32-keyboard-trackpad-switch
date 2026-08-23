#pragma once

#include "esp_err.h"
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t nvs_handle_t;

typedef enum {
    NVS_READONLY,
    NVS_READWRITE
} nvs_open_mode_t;

#define MOCK_NVS_MAX_ENTRIES 64
#define MOCK_NVS_KEY_MAX_LEN 16
#define MOCK_NVS_VAL_MAX_LEN 64
#define MOCK_NVS_NS_MAX_LEN 16

typedef enum {
    MOCK_NVS_TYPE_NONE = 0,
    MOCK_NVS_TYPE_I8,
    MOCK_NVS_TYPE_STR,
} mock_nvs_type_t;

typedef struct {
    char ns[MOCK_NVS_NS_MAX_LEN];
    char key[MOCK_NVS_KEY_MAX_LEN];
    mock_nvs_type_t type;
    int8_t val_i8;
    char val_str[MOCK_NVS_VAL_MAX_LEN];
} mock_nvs_entry_t;

/* Global state for mock NVS */
extern mock_nvs_entry_t g_mock_nvs_entries[MOCK_NVS_MAX_ENTRIES];
extern size_t g_mock_nvs_count;
extern bool g_mock_nvs_fail_open;

void mock_nvs_reset(void);
void mock_nvs_set_entry_i8(const char *ns, const char *key, int8_t val);
void mock_nvs_set_entry_str(const char *ns, const char *key, const char *val);

esp_err_t nvs_open(const char *name, nvs_open_mode_t open_mode, nvs_handle_t *out_handle);
void nvs_close(nvs_handle_t handle);
esp_err_t nvs_commit(nvs_handle_t handle);

esp_err_t nvs_get_i8(nvs_handle_t handle, const char *key, int8_t *out_value);
esp_err_t nvs_set_i8(nvs_handle_t handle, const char *key, int8_t value);

esp_err_t nvs_get_str(nvs_handle_t handle, const char *key, char *out_value, size_t *length);
esp_err_t nvs_set_str(nvs_handle_t handle, const char *key, const char *value);

esp_err_t nvs_erase_key(nvs_handle_t handle, const char *key);

#ifdef __cplusplus
}
#endif
