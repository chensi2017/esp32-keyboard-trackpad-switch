#define ble_hid_keyboard_report capture_keyboard
#include <assert.h>
#include <string.h>
#include "../main/bt_conn.c"
#undef ble_hid_keyboard_report

bool g_mock_ssp_last_accept;
esp_bd_addr_t g_mock_ssp_last_bda;
bool g_mock_pin_last_accept, g_mock_passkey_last_accept;
esp_bt_gap_cb_t g_mock_bt_gap_cb;
static uint8_t last[11];
void capture_keyboard(const uint8_t report[11]) { memcpy(last, report, 11); }

static void input(uint8_t modifier, uint8_t key)
{
    uint8_t raw[8] = {modifier, 0, key, 0, 0, 0, 0, 0};
    esp_hidh_event_data_t data = {0};
    data.input.dev = (esp_hidh_dev_t *)1;
    data.input.report_id = 1;
    data.input.length = 8;
    data.input.data = raw;
    hidh_cb(NULL, NULL, ESP_HIDH_INPUT_EVENT, &data);
}

int main(void)
{
    mock_nvs_reset();
    assert(bt_conn_init() == ESP_OK);
    s_transport = ESP_HID_TRANSPORT_BLE;
    s_state = BT_CONN_STATE_CONNECTED;
    s_dev = (esp_hidh_dev_t *)1;
    snprintf(s_bda, sizeof(s_bda), "aa:bb:cc:dd:ee:ff");
    input(2, 4);
    assert(last[0] == 2 && last[2] == 4);
    bt_conn_pointer_switch_prepare();
    input(2, 5);
    const uint8_t released[11] = {0};
    assert(!memcmp(last, released, 11));
    input(0, 0);
    input(0, 6);
    assert(last[0] == 0 && last[2] == 6);
    esp_hidh_event_data_t data = {0};
    data.close.dev = s_dev;
    hidh_cb(NULL, NULL, ESP_HIDH_CLOSE_EVENT, &data);
    assert(!memcmp(last, released, 11));
    assert(s_state == BT_CONN_STATE_DISCONNECTED);
    puts("keyboard_switch_test: held modifiers blocked until release; keyboard disconnect releases keys passed");
}
