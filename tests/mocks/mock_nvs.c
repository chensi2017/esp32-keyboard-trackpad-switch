#include "nvs.h"
#include <stdio.h>
#include <string.h>

mock_nvs_entry_t g_mock_nvs_entries[MOCK_NVS_MAX_ENTRIES];
size_t g_mock_nvs_count = 0;
bool g_mock_nvs_fail_open = false;

static char s_handle_ns[16] = "";

void mock_nvs_reset(void)
{
    memset(g_mock_nvs_entries, 0, sizeof(g_mock_nvs_entries));
    g_mock_nvs_count = 0;
    g_mock_nvs_fail_open = false;
    s_handle_ns[0] = '\0';
}

void mock_nvs_set_entry_i8(const char *ns, const char *key, int8_t val)
{
    for (size_t i = 0; i < g_mock_nvs_count; i++) {
        if (strcmp(g_mock_nvs_entries[i].ns, ns) == 0 && strcmp(g_mock_nvs_entries[i].key, key) == 0) {
            g_mock_nvs_entries[i].type = MOCK_NVS_TYPE_I8;
            g_mock_nvs_entries[i].val_i8 = val;
            return;
        }
    }
    if (g_mock_nvs_count < MOCK_NVS_MAX_ENTRIES) {
        snprintf(g_mock_nvs_entries[g_mock_nvs_count].ns, sizeof(g_mock_nvs_entries[g_mock_nvs_count].ns), "%s", ns);
        snprintf(g_mock_nvs_entries[g_mock_nvs_count].key, sizeof(g_mock_nvs_entries[g_mock_nvs_count].key), "%s", key);
        g_mock_nvs_entries[g_mock_nvs_count].type = MOCK_NVS_TYPE_I8;
        g_mock_nvs_entries[g_mock_nvs_count].val_i8 = val;
        g_mock_nvs_count++;
    }
}

void mock_nvs_set_entry_str(const char *ns, const char *key, const char *val)
{
    for (size_t i = 0; i < g_mock_nvs_count; i++) {
        if (strcmp(g_mock_nvs_entries[i].ns, ns) == 0 && strcmp(g_mock_nvs_entries[i].key, key) == 0) {
            g_mock_nvs_entries[i].type = MOCK_NVS_TYPE_STR;
            snprintf(g_mock_nvs_entries[i].val_str, sizeof(g_mock_nvs_entries[i].val_str), "%s", val);
            return;
        }
    }
    if (g_mock_nvs_count < MOCK_NVS_MAX_ENTRIES) {
        snprintf(g_mock_nvs_entries[g_mock_nvs_count].ns, sizeof(g_mock_nvs_entries[g_mock_nvs_count].ns), "%s", ns);
        snprintf(g_mock_nvs_entries[g_mock_nvs_count].key, sizeof(g_mock_nvs_entries[g_mock_nvs_count].key), "%s", key);
        g_mock_nvs_entries[g_mock_nvs_count].type = MOCK_NVS_TYPE_STR;
        snprintf(g_mock_nvs_entries[g_mock_nvs_count].val_str, sizeof(g_mock_nvs_entries[g_mock_nvs_count].val_str), "%s", val);
        g_mock_nvs_count++;
    }
}

esp_err_t nvs_open(const char *name, nvs_open_mode_t open_mode, nvs_handle_t *out_handle)
{
    (void)open_mode;
    if (g_mock_nvs_fail_open) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    if (!name || !out_handle) {
        return ESP_ERR_INVALID_ARG;
    }
    snprintf(s_handle_ns, sizeof(s_handle_ns), "%s", name);
    *out_handle = 1;
    return ESP_OK;
}

void nvs_close(nvs_handle_t handle)
{
    (void)handle;
}

esp_err_t nvs_commit(nvs_handle_t handle)
{
    (void)handle;
    return ESP_OK;
}

esp_err_t nvs_get_i8(nvs_handle_t handle, const char *key, int8_t *out_value)
{
    (void)handle;
    if (!key || !out_value) return ESP_ERR_INVALID_ARG;
    for (size_t i = 0; i < g_mock_nvs_count; i++) {
        if (strcmp(g_mock_nvs_entries[i].ns, s_handle_ns) == 0 &&
            strcmp(g_mock_nvs_entries[i].key, key) == 0 &&
            g_mock_nvs_entries[i].type == MOCK_NVS_TYPE_I8) {
            *out_value = g_mock_nvs_entries[i].val_i8;
            return ESP_OK;
        }
    }
    return ESP_ERR_NVS_NOT_FOUND;
}

esp_err_t nvs_set_i8(nvs_handle_t handle, const char *key, int8_t value)
{
    (void)handle;
    if (!key) return ESP_ERR_INVALID_ARG;
    mock_nvs_set_entry_i8(s_handle_ns, key, value);
    return ESP_OK;
}

esp_err_t nvs_get_str(nvs_handle_t handle, const char *key, char *out_value, size_t *length)
{
    (void)handle;
    if (!key || !length) return ESP_ERR_INVALID_ARG;
    for (size_t i = 0; i < g_mock_nvs_count; i++) {
        if (strcmp(g_mock_nvs_entries[i].ns, s_handle_ns) == 0 &&
            strcmp(g_mock_nvs_entries[i].key, key) == 0 &&
            g_mock_nvs_entries[i].type == MOCK_NVS_TYPE_STR) {
            size_t req_len = strlen(g_mock_nvs_entries[i].val_str) + 1;
            if (out_value == NULL) {
                *length = req_len;
                return ESP_OK;
            }
            if (*length < req_len) {
                *length = req_len;
                return ESP_ERR_NVS_INVALID_LENGTH;
            }
            snprintf(out_value, *length, "%s", g_mock_nvs_entries[i].val_str);
            *length = req_len;
            return ESP_OK;
        }
    }
    return ESP_ERR_NVS_NOT_FOUND;
}

esp_err_t nvs_set_str(nvs_handle_t handle, const char *key, const char *value)
{
    (void)handle;
    if (!key || !value) return ESP_ERR_INVALID_ARG;
    mock_nvs_set_entry_str(s_handle_ns, key, value);
    return ESP_OK;
}

esp_err_t nvs_erase_key(nvs_handle_t handle, const char *key)
{
    (void)handle;
    if (!key) return ESP_ERR_INVALID_ARG;
    for (size_t i = 0; i < g_mock_nvs_count; i++) {
        if (strcmp(g_mock_nvs_entries[i].ns, s_handle_ns) == 0 &&
            strcmp(g_mock_nvs_entries[i].key, key) == 0) {
            for (size_t j = i; j + 1 < g_mock_nvs_count; j++) {
                g_mock_nvs_entries[j] = g_mock_nvs_entries[j + 1];
            }
            g_mock_nvs_count--;
            return ESP_OK;
        }
    }
    return ESP_ERR_NVS_NOT_FOUND;
}
