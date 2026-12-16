/* Exercise actual BLE event handlers with a captured HID transport. */
#define TEST_CAPTURE_HID
#include <assert.h>
#include <string.h>
#include "../main/ble_hid.c"

static unsigned sent;
static size_t ids[16], sizes[16];
static uint8_t reports[16][11];
void test_capture_hid(size_t id, const uint8_t *data, size_t length)
{
    assert(sent < 16 && length <= 11);
    ids[sent] = id;
    sizes[sent] = length;
    memcpy(reports[sent], data, length);
    sent++;
}

static void connect_and_authenticate(void)
{
    esp_hidd_event_data_t data = {0};
    hidd_cb(NULL, NULL, ESP_HIDD_CONNECT_EVENT, &data);
    esp_ble_gap_cb_param_t gap = {0};
    gap.ble_security.auth_cmpl.success = true;
    ble_gap_cb(ESP_GAP_BLE_AUTH_CMPL_EVT, &gap);
}

int main(void)
{
    assert(ble_hid_init() == ESP_OK);
    uint8_t pointer[5] = {1, 4, 0, 0xff, 0xff};
    assert(!ble_hid_pointer_report(pointer));
    assert(!ble_hid_pointer_report(NULL));
    assert(sent == 0);
    connect_and_authenticate();
    assert(ble_hid_pointer_report(pointer));
    assert(sent == 1 && ids[0] == 2 && sizes[0] == 5);
    assert(memcmp(reports[0], pointer, 5) == 0);
    assert(ble_hid_switch_slot(1) == ESP_OK);
    assert(sent == 3 && ids[1] == 1 && ids[2] == 2);
    for (size_t i = 0; i < sizes[1]; i++) assert(reports[1][i] == 0);
    for (size_t i = 0; i < sizes[2]; i++) assert(reports[2][i] == 0);
    assert(!ble_hid_pointer_report(pointer));
    uint8_t keys[11] = {1};
    ble_hid_keyboard_report(keys);
    assert(sent == 3);
    esp_hidd_event_data_t data = {0};
    hidd_cb(NULL, NULL, ESP_HIDD_DISCONNECT_EVENT, &data);
    assert(!ble_hid_pointer_report(pointer));
    connect_and_authenticate();
    assert(ble_hid_pointer_report(pointer));
    assert(sent == 4 && ids[3] == 2);
    hidd_cb(NULL, NULL, ESP_HIDD_DISCONNECT_EVENT, &data);
    /* Actual bonded-Mac trace: GAP auth completes before HID CONNECT. */
    esp_ble_gap_cb_param_t gap = {0};
    gap.ble_security.auth_cmpl.success = true;
    ble_gap_cb(ESP_GAP_BLE_AUTH_CMPL_EVT, &gap);
    assert(!ble_hid_pointer_report(pointer));
    hidd_cb(NULL, NULL, ESP_HIDD_CONNECT_EVENT, &data);
    assert(ble_hid_pointer_report(pointer));
    assert(sent == 5 && ids[4] == 2);
    puts("pointer_switch_test: release old host, block while switching, resume authenticated host passed");
}
