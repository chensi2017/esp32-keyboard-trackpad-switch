/* Independent pointer HID link. Keyboard ownership stays in bt_conn.c. */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "nvs.h"
#include "ble_hid.h"
#include "pointer_report.h"
#include "mouse_report.h"
#include "side_switch.h"
#include "local_control.h"
#include "trackpad_link.h"
#ifdef ESP_PLATFORM
#include "hid_open.h"
#include "battery_monitor.h"
#endif

static const char *TAG = "pointer";
static SemaphoreHandle_t lock;
static trackpad_link_status_t status;
static esp_bd_addr_t target;
static esp_hidh_dev_t *device;
static bool ready, opening, waiting_for_release;
static uint8_t buttons;
static mouse_layout_t mouse_layout;
static uint8_t mouse_map_index;
static uint8_t transport = ESP_HID_TRANSPORT_BT, address_type;
static bool maus_side_enabled;
static side_switch_t side_switch;
static uint32_t pointer_now_ms(void)
{
#ifdef ESP_PLATFORM
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
#else
    return 0;
#endif
}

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
        ESP_LOGI(TAG, "Connecting independent pointer link transport=%u", transport);
        if (transport == ESP_HID_TRANSPORT_BT)
            esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_NON_DISCOVERABLE);
#ifdef ESP_PLATFORM
        if (transport == ESP_HID_TRANSPORT_BLE) esp_ble_gap_stop_scanning();
        esp_hidh_dev_t *opened = bridge_hid_open(address, transport, address_type);
#else
        esp_hidh_dev_t *opened = esp_hidh_dev_open(address, transport, address_type);
#endif
        if (opened == NULL) {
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
        int8_t enabled = status.enabled;
        if (nvs_get_i8(nvs, "enabled", &enabled) == ESP_OK) status.enabled = enabled != 0;
        int8_t value;
        if (nvs_get_i8(nvs, "transport", &value) == ESP_OK) transport = value;
        if (nvs_get_i8(nvs, "addr_type", &value) == ESP_OK) address_type = value;
        nvs_close(nvs);
    }
    return xTaskCreate(reconnect_task, "pointer_link", 6144, NULL, 5, NULL) == pdPASS
           ? ESP_OK : ESP_ERR_NO_MEM;
}

void trackpad_link_ready(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    ready = true;
    xSemaphoreGive(lock);
}

static esp_err_t connect_pointer(const char *bda, uint8_t kind, uint8_t type)
{
    esp_bd_addr_t address;
    if (!lock || !parse_address(bda, address)) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(lock, portMAX_DELAY);
    if ((device || opening) && (memcmp(target, address, 6) || transport != kind)) {
        xSemaphoreGive(lock);
        return ESP_ERR_INVALID_STATE;
    }
    nvs_handle_t nvs;
    esp_err_t error = nvs_open("trackpad", NVS_READWRITE, &nvs);
    if (error != ESP_OK) { xSemaphoreGive(lock); return error; }
    error = nvs_set_str(nvs, "bda", bda);
    if (error == ESP_OK) error = nvs_set_i8(nvs, "enabled", 1);
    if (error == ESP_OK) error = nvs_set_i8(nvs, "transport", kind);
    if (error == ESP_OK) error = nvs_set_i8(nvs, "addr_type", type);
    if (error == ESP_OK) error = nvs_commit(nvs);
    nvs_close(nvs);
    if (error != ESP_OK) { xSemaphoreGive(lock); return error; }
    memcpy(target, address, 6);
    snprintf(status.bda, sizeof(status.bda), "%s", bda);
    status.enabled = true;
    transport = kind; address_type = type;
    xSemaphoreGive(lock);
    return kind == ESP_HID_TRANSPORT_BT ?
        esp_bt_gap_set_scan_mode(ESP_BT_CONNECTABLE, ESP_BT_NON_DISCOVERABLE) : ESP_OK;
}

esp_err_t trackpad_link_connect(const char *bda)
{ return connect_pointer(bda, ESP_HID_TRANSPORT_BT, 0); }
esp_err_t trackpad_link_connect_ble(const char *bda, uint8_t type)
{ return type > 3 ? ESP_ERR_INVALID_ARG : connect_pointer(bda, ESP_HID_TRANSPORT_BLE, type); }

bool trackpad_link_enabled(void)
{
    if (!lock) return false;
    xSemaphoreTake(lock, portMAX_DELAY);
    bool enabled = status.enabled && transport == ESP_HID_TRANSPORT_BT;
    xSemaphoreGive(lock);
    return enabled;
}

esp_err_t trackpad_link_disable(void)
{
    if (!lock) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (opening) { xSemaphoreGive(lock); return ESP_ERR_INVALID_STATE; }
    nvs_handle_t nvs;
    esp_err_t error = nvs_open("trackpad", NVS_READWRITE, &nvs);
    if (error != ESP_OK) { xSemaphoreGive(lock); return error; }
    error = nvs_set_i8(nvs, "enabled", 0);
    if (error == ESP_OK) error = nvs_commit(nvs);
    nvs_close(nvs);
    if (error != ESP_OK) { xSemaphoreGive(lock); return error; }
    status.enabled = false;
    status.state = 0;
    esp_hidh_dev_t *old = device;
    device = NULL;
    buttons = 0;
    xSemaphoreGive(lock);
#ifdef ESP_PLATFORM
    battery_monitor_detach(BATTERY_POINTER);
#endif
    const uint8_t released[7] = {0};
    ble_hid_pointer_report(released);
    if (old) esp_hidh_dev_close(old);
    return ESP_OK;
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
        bool valid = false;
        if (param->open.status == ESP_OK) {
            if (transport == ESP_HID_TRANSPORT_BT)
                valid = esp_hidh_dev_vendor_id_get(dev) == 0x004c &&
                        esp_hidh_dev_product_id_get(dev) == 0x0265;
#ifdef ESP_PLATFORM
            else {
                size_t count = 0; esp_hid_raw_report_map_t *maps = NULL;
                if (esp_hidh_dev_report_maps_get(dev, &count, &maps) == ESP_OK)
                    for (size_t m = 0; m < count && !valid; m++)
                        if (mouse_layout_parse(&mouse_layout, maps[m].data, maps[m].len)) {
                            mouse_map_index = m; valid = true;
                        }
                ESP_LOGI(TAG, "BLE mouse VID=%04x PID=%04x layout fields=%u valid=%d",
                         esp_hidh_dev_vendor_id_get(dev), esp_hidh_dev_product_id_get(dev),
                         mouse_layout.count, valid);
            }
#endif
        }
        xSemaphoreTake(lock, portMAX_DELAY);
        opening = false;
        const char *name = esp_hidh_dev_name_get(dev);
        maus_side_enabled = valid && transport == ESP_HID_TRANSPORT_BLE && name &&
                            !strcmp(name, "Maus@LOFREE");
        side_switch = (side_switch_t){.opened_ms=pointer_now_ms()};
        status.state = valid ? 2 : 3;
        device = valid ? dev : NULL;
        buttons = 0;
        waiting_for_release = false;
        if (valid) status.connections++;
        xSemaphoreGive(lock);
#ifdef ESP_PLATFORM
        if (valid) battery_monitor_attach(BATTERY_POINTER, esp_hidh_dev_bda_get(dev), name,
                                          transport==ESP_HID_TRANSPORT_BLE);
#endif
        ESP_LOGI(TAG, "Pointer opened valid=%d status=%s", valid, esp_err_to_name(param->open.status));
        if (!valid && param->open.status == ESP_OK) esp_hidh_dev_close(dev);
    } else if (event == ESP_HIDH_CLOSE_EVENT) {
#ifdef ESP_PLATFORM
        battery_monitor_detach(BATTERY_POINTER);
#endif
        xSemaphoreTake(lock, portMAX_DELAY);
        device = NULL;
        maus_side_enabled = false;
        opening = false;
        status.state = 3;
        buttons = 0;
        waiting_for_release = false;
        xSemaphoreGive(lock);
        const uint8_t release[7] = {0};
        ble_hid_pointer_report(release);
        ESP_LOGI(TAG, "Pointer disconnected; keyboard link kept");
    } else if (event == ESP_HIDH_INPUT_EVENT) {
        pointer_report_t pointer;
        bool decoded = transport == ESP_HID_TRANSPORT_BT ?
            pointer_report_decode(param->input.report_id, param->input.data,
                                  param->input.length, &pointer) :
            (param->input.map_index == mouse_map_index &&
             mouse_report_decode(&mouse_layout, param->input.report_id,
                                 param->input.data, param->input.length, &pointer));
        xSemaphoreTake(lock, portMAX_DELAY);
        bool request_switch = device == dev && status.state == 2 && maus_side_enabled &&
            param->input.map_index == mouse_map_index &&
            side_switch_report(&side_switch, param->input.report_id, param->input.data,
                               param->input.length, pointer_now_ms());
        xSemaphoreGive(lock);
        if (request_switch) local_control_request_switch();
        if (!decoded) return true;
        xSemaphoreTake(lock, portMAX_DELAY);
        bool connected = device == dev && status.state == 2;
        if (connected) {
            status.rx++;
            if (pointer.dx || pointer.dy || pointer.wheel || pointer.pan) status.moves++;
            if (pointer.buttons && !buttons) status.clicks++;
            buttons = pointer.buttons;
            if (!buttons) waiting_for_release = false;
            if (waiting_for_release) pointer.buttons = 0;
        }
        xSemaphoreGive(lock);
        if (!connected) return true;
        uint8_t report[7];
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
        ESP_LOGI(TAG, "Pointer authentication status=%u", param->auth_cmpl.stat);
    }
    return true;
}

#ifdef ESP_PLATFORM
bool trackpad_link_ble_gap_event(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param)
{
    uint8_t *peer = NULL;
    switch (event) {
    case ESP_GAP_BLE_SEC_REQ_EVT: peer = param->ble_security.ble_req.bd_addr; break;
    case ESP_GAP_BLE_NC_REQ_EVT:
    case ESP_GAP_BLE_PASSKEY_NOTIF_EVT: peer = param->ble_security.key_notif.bd_addr; break;
    case ESP_GAP_BLE_AUTH_CMPL_EVT: peer = param->ble_security.auth_cmpl.bd_addr; break;
    default: return false;
    }
    if (transport != ESP_HID_TRANSPORT_BLE || !owns(peer)) return false;
    if (event == ESP_GAP_BLE_SEC_REQ_EVT) esp_ble_gap_security_rsp(peer, true);
    else if (event == ESP_GAP_BLE_NC_REQ_EVT) esp_ble_confirm_reply(peer, true);
    else if (event == ESP_GAP_BLE_AUTH_CMPL_EVT)
        ESP_LOGI(TAG, "Pointer BLE authentication success=%d reason=0x%02x",
                 param->ble_security.auth_cmpl.success, param->ble_security.auth_cmpl.fail_reason);
    return true;
}
#endif
