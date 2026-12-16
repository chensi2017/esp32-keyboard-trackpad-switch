/* Independent Classic HID link. Keyboard ownership stays in bt_conn.c. */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "nvs.h"
#include "ble_hid.h"
#include "pointer_report.h"
#include "trackpad_link.h"

static const char *TAG = "trackpad";
static SemaphoreHandle_t lock;
static trackpad_link_status_t status;
static esp_bd_addr_t target;
static esp_hidh_dev_t *device;
static bool ready, opening, waiting_for_release;
static uint8_t buttons;

static bool parse_address(const char *text, esp_bd_addr_t out)
{
    unsigned b[6];
    if (!text || strlen(text) != 17 ||
        sscanf(text, "%2x:%2x:%2x:%2x:%2x:%2x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) != 6)
        return false;
    for (unsigned i = 0; i < 6; i++) out[i] = (uint8_t)b[i];
    return true;
}

static bool owns(const uint8_t *bda)
{
    if (!lock || !bda) return false;
    xSemaphoreTake(lock, portMAX_DELAY);
    bool match = status.enabled && !memcmp(target, bda, 6);
    xSemaphoreGive(lock);
    return match;
}

static void reconnect_task(void *arg)
{
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(5000));
        esp_bd_addr_t address;
        xSemaphoreTake(lock, portMAX_DELAY);
        bool connect = ready && status.enabled && !opening && device == NULL;
        if (connect) {
            memcpy(address, target, 6);
            opening = true;
            status.state = 1;
        }
        xSemaphoreGive(lock);
        if (!connect) continue;
        ESP_LOGI(TAG, "Connecting independent trackpad link");
        esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
        if (esp_hidh_dev_open(address, ESP_HID_TRANSPORT_BT, 0) == NULL) {
            xSemaphoreTake(lock, portMAX_DELAY);
            opening = false;
            status.state = 3;
            xSemaphoreGive(lock);
        }
    }
}

esp_err_t trackpad_link_init(void)
{
    if (lock) return ESP_OK;
    lock = xSemaphoreCreateMutex();
    if (!lock) return ESP_ERR_NO_MEM;
    nvs_handle_t nvs;
    if (nvs_open("trackpad", NVS_READONLY, &nvs) == ESP_OK) {
        size_t length = sizeof(status.bda);
        if (nvs_get_str(nvs, "bda", status.bda, &length) == ESP_OK &&
            parse_address(status.bda, target)) status.enabled = true;
        nvs_close(nvs);
    }
    return xTaskCreate(reconnect_task, "trackpad_link", 4096, NULL, 5, NULL) == pdPASS
           ? ESP_OK : ESP_ERR_NO_MEM;
}

void trackpad_link_ready(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    ready = true;
    xSemaphoreGive(lock);
}

esp_err_t trackpad_link_connect(const char *bda)
{
    esp_bd_addr_t address;
    if (!lock || !parse_address(bda, address)) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(lock, portMAX_DELAY);
    if ((device || opening) && memcmp(target, address, 6)) {
        xSemaphoreGive(lock);
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreGive(lock);
    nvs_handle_t nvs;
    esp_err_t error = nvs_open("trackpad", NVS_READWRITE, &nvs);
    if (error != ESP_OK) return error;
    error = nvs_set_str(nvs, "bda", bda);
    if (error == ESP_OK) error = nvs_commit(nvs);
    nvs_close(nvs);
    if (error != ESP_OK) return error;
    xSemaphoreTake(lock, portMAX_DELAY);
    memcpy(target, address, 6);
    snprintf(status.bda, sizeof(status.bda), "%s", bda);
    status.enabled = true;
    xSemaphoreGive(lock);
    return esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
}

bool trackpad_link_enabled(void)
{
    if (!lock) return false;
    xSemaphoreTake(lock, portMAX_DELAY);
    bool enabled = status.enabled;
    xSemaphoreGive(lock);
    return enabled;
}

void trackpad_link_snapshot(trackpad_link_status_t *out)
{
    memset(out, 0, sizeof(*out));
    if (!lock) return;
    xSemaphoreTake(lock, portMAX_DELAY);
    *out = status;
    xSemaphoreGive(lock);
}

void trackpad_link_switch_prepare(void)
{
    if (!lock) return;
    xSemaphoreTake(lock, portMAX_DELAY);
    waiting_for_release = buttons != 0;
    xSemaphoreGive(lock);
}

bool trackpad_link_hid_event(esp_hidh_event_t event, esp_hidh_event_data_t *param)
{
    esp_hidh_dev_t *dev = NULL;
    if (event == ESP_HIDH_OPEN_EVENT) dev = param->open.dev;
    else if (event == ESP_HIDH_CLOSE_EVENT) dev = param->close.dev;
    else if (event == ESP_HIDH_INPUT_EVENT) dev = param->input.dev;
    else if (event == ESP_HIDH_FEATURE_EVENT) dev = param->feature.dev;
    else return false;
    if (!dev || !owns(esp_hidh_dev_bda_get(dev))) return false;

    if (event == ESP_HIDH_OPEN_EVENT) {
        bool valid = param->open.status == ESP_OK &&
                     esp_hidh_dev_vendor_id_get(dev) == 0x004c &&
                     esp_hidh_dev_product_id_get(dev) == 0x0265;
        xSemaphoreTake(lock, portMAX_DELAY);
        opening = false;
        status.state = valid ? 2 : 3;
        device = valid ? dev : NULL;
        buttons = 0;
        waiting_for_release = false;
        if (valid) status.connections++;
        xSemaphoreGive(lock);
        ESP_LOGI(TAG, "Trackpad opened valid=%d status=%s", valid, esp_err_to_name(param->open.status));
        if (!valid && param->open.status == ESP_OK) esp_hidh_dev_close(dev);
    } else if (event == ESP_HIDH_CLOSE_EVENT) {
        xSemaphoreTake(lock, portMAX_DELAY);
        device = NULL;
        opening = false;
        status.state = 3;
        buttons = 0;
        waiting_for_release = false;
        xSemaphoreGive(lock);
        const uint8_t release[5] = {0};
        ble_hid_pointer_report(release);
        ESP_LOGI(TAG, "Trackpad disconnected; keyboard link kept");
    } else if (event == ESP_HIDH_INPUT_EVENT) {
        pointer_report_t pointer;
        if (!pointer_report_decode(param->input.report_id, param->input.data,
                                   param->input.length, &pointer)) return true;
        xSemaphoreTake(lock, portMAX_DELAY);
        bool connected = device == dev && status.state == 2;
        if (connected) {
            status.rx++;
            if (pointer.dx || pointer.dy) status.moves++;
            if (pointer.buttons && !buttons) status.clicks++;
            buttons = pointer.buttons;
            if (!buttons) waiting_for_release = false;
            if (waiting_for_release) pointer.buttons = 0;
        }
        xSemaphoreGive(lock);
        if (!connected) return true;
        uint8_t report[5];
        pointer_report_encode(&pointer, report);
        if (ble_hid_pointer_report(report)) {
            xSemaphoreTake(lock, portMAX_DELAY);
            status.tx++;
            xSemaphoreGive(lock);
        }
    }
    return true;
}

bool trackpad_link_gap_event(esp_bt_gap_cb_event_t event, esp_bt_gap_cb_param_t *param)
{
    uint8_t *peer = NULL;
    switch (event) {
    case ESP_BT_GAP_PIN_REQ_EVT: peer = param->pin_req.bda; break;
    case ESP_BT_GAP_CFM_REQ_EVT: peer = param->cfm_req.bda; break;
    case ESP_BT_GAP_AUTH_CMPL_EVT: peer = param->auth_cmpl.bda; break;
    case ESP_BT_GAP_KEY_NOTIF_EVT: peer = param->key_notif.bda; break;
    case ESP_BT_GAP_KEY_REQ_EVT: peer = param->key_req.bda; break;
    default: return false;
    }
    if (!owns(peer)) return false;
    if (event == ESP_BT_GAP_PIN_REQ_EVT) {
        esp_bt_pin_code_t pin = {'0', '0', '0', '0'};
        if (param->pin_req.min_16_digit) memset(pin, 0, sizeof(pin));
        esp_bt_gap_pin_reply(peer, true, param->pin_req.min_16_digit ? 16 : 4, pin);
    } else if (event == ESP_BT_GAP_CFM_REQ_EVT) {
        esp_bt_gap_ssp_confirm_reply(peer, true);
    } else if (event == ESP_BT_GAP_KEY_REQ_EVT) {
        esp_bt_gap_ssp_passkey_reply(peer, false, 0);
    } else if (event == ESP_BT_GAP_AUTH_CMPL_EVT) {
        ESP_LOGI(TAG, "Trackpad authentication status=%u", param->auth_cmpl.stat);
    }
    return true;
}
