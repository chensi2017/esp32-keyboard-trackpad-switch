#define TEST_MULTI_DEVICE
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../main/trackpad_link.c"

bool g_mock_ssp_last_accept;
esp_bd_addr_t g_mock_ssp_last_bda;
bool g_mock_pin_last_accept, g_mock_passkey_last_accept;
esp_bt_gap_cb_t g_mock_bt_gap_cb;
bool local_control_request_switch(void) { return true; }
static unsigned sent;
static uint8_t last_pointer[7];
bool ble_hid_pointer_report(const uint8_t report[7])
{
    memcpy(last_pointer, report, 7);
    sent++;
    return true;
}

static void input(esp_hidh_dev_t *dev, uint8_t buttons, uint8_t dx)
{
    uint8_t raw[7] = {buttons, dx, 0, 0, 0, 0, 0};
    esp_hidh_event_data_t event = {0};
    event.input.dev = dev;
    event.input.report_id = 2;
    event.input.length = sizeof(raw);
    event.input.data = raw;
    assert(trackpad_link_hid_event(ESP_HIDH_INPUT_EVENT, &event));
}

int main(void)
{
    mock_nvs_reset();
    mock_nvs_set_entry_str("upstream", "bda", "10:20:30:40:50:60");
    assert(trackpad_link_init() == ESP_OK);
    assert(!trackpad_link_enabled());
    trackpad_link_ready();
    assert(trackpad_link_connect("aa:bb:cc:dd:ee:ff") == ESP_OK);
    assert(trackpad_link_enabled());
    esp_hidh_dev_t *pad = (esp_hidh_dev_t *)1;
    esp_hidh_dev_t *keyboard = (esp_hidh_dev_t *)2;
    esp_hidh_event_data_t event = {0};
    event.open.dev = keyboard;
    event.open.status = ESP_OK;
    assert(!trackpad_link_hid_event(ESP_HIDH_OPEN_EVENT, &event));
    event.open.dev = pad;
    assert(trackpad_link_hid_event(ESP_HIDH_OPEN_EVENT, &event));
    trackpad_link_status_t snapshot;
    trackpad_link_snapshot(&snapshot);
    assert(snapshot.state == 2 && snapshot.connections == 1);
    input(pad, 1, 4);
    assert(sent == 1 && last_pointer[0] == 1 && last_pointer[1] == 4);
    trackpad_link_switch_prepare();
    input(pad, 1, 2);
    assert(last_pointer[0] == 0 && last_pointer[1] == 2);
    input(pad, 0, 0);
    input(pad, 1, 0);
    assert(last_pointer[0] == 1);
    trackpad_link_snapshot(&snapshot);
    assert(snapshot.rx == 4 && snapshot.tx == 4 && snapshot.moves == 2 && snapshot.clicks == 2);
    event.close.dev = keyboard;
    assert(!trackpad_link_hid_event(ESP_HIDH_CLOSE_EVENT, &event));
    trackpad_link_snapshot(&snapshot);
    assert(snapshot.state == 2);
    event.close.dev = pad;
    assert(trackpad_link_hid_event(ESP_HIDH_CLOSE_EVENT, &event));
    trackpad_link_snapshot(&snapshot);
    assert(snapshot.state == 3 && last_pointer[0] == 0 && sent == 5);
    event.open.dev = pad;
    event.open.status = ESP_OK;
    assert(trackpad_link_hid_event(ESP_HIDH_OPEN_EVENT, &event));
    trackpad_link_snapshot(&snapshot);
    assert(snapshot.state == 2 && snapshot.connections == 2 && snapshot.rx == 4);
    nvs_handle_t nvs;
    assert(nvs_open("upstream", NVS_READONLY, &nvs) == ESP_OK);
    char saved_keyboard[32]; size_t length = sizeof(saved_keyboard);
    assert(nvs_get_str(nvs, "bda", saved_keyboard, &length) == ESP_OK);
    assert(!strcmp(saved_keyboard, "10:20:30:40:50:60"));
    nvs_close(nvs);
    esp_bt_gap_cb_param_t gap = {0};
    memcpy(gap.cfm_req.bda, esp_hidh_dev_bda_get(pad), 6);
    assert(trackpad_link_gap_event(ESP_BT_GAP_CFM_REQ_EVT, &gap));
    assert(g_mock_ssp_last_accept);
    memcpy(gap.cfm_req.bda, esp_hidh_dev_bda_get(keyboard), 6);
    assert(!trackpad_link_gap_event(ESP_BT_GAP_CFM_REQ_EVT, &gap));
    puts("dual_device_test: independent routing, storage, reconnect and switch button suppression passed");
}
