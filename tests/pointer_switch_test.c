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

static void configure_hid(void)
{
    uint8_t leds=0;
    esp_hidd_event_data_t event={0};
    event.output.report_id=1; event.output.length=1; event.output.data=&leds;
    unsigned saved=sent;
    hidd_cb(NULL,NULL,ESP_HIDD_OUTPUT_EVENT,&event);
    assert(s_input_ready);
    /* Initial releases are tested separately; retain this suite's send indexes. */
    while (input_pump(0)) {}
    sent=saved;
}

static void connect_and_authenticate(void)
{
    /* A physical reconnect follows completion of the requested identity. */
    s_identity_requested=false; s_pending_identity=0xff;
    esp_hidd_event_data_t data = {0};
    hidd_cb(NULL, NULL, ESP_HIDD_CONNECT_EVENT, &data);
    esp_ble_gap_cb_param_t gap = {0};
    gap.ble_security.auth_cmpl.success = true;
    ble_gap_cb(ESP_GAP_BLE_AUTH_CMPL_EVT, &gap);
    configure_hid();
}

int main(void)
{
    assert(ble_hid_init() == ESP_OK);
    uint8_t pointer[7] = {1, 4, 0, 0xff, 0xff};
    assert(!ble_hid_pointer_report(pointer));
    assert(!ble_hid_pointer_report(NULL));
    assert(sent == 0);
    connect_and_authenticate();
    assert(ble_hid_pointer_report(pointer));
    assert(input_pump(0));
    assert(sent == 1 && ids[0] == 2 && sizes[0] == 7);
    assert(memcmp(reports[0], pointer, 7) == 0);
    /* A queued old-host frame must not reach the newly authenticated host. */
    assert(ble_hid_pointer_report(pointer));
    assert(ble_hid_switch_slot(1) == ESP_OK);
    assert(!input_pump(0));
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
    assert(input_pump(0));
    assert(sent == 4 && ids[3] == 2);
    hidd_cb(NULL, NULL, ESP_HIDD_DISCONNECT_EVENT, &data);
    /* Actual bonded-Mac trace: GAP auth completes before HID CONNECT. */
    esp_ble_gap_cb_param_t gap = {0};
    gap.ble_security.auth_cmpl.success = true;
    ble_gap_cb(ESP_GAP_BLE_AUTH_CMPL_EVT, &gap);
    assert(!ble_hid_pointer_report(pointer));
    hidd_cb(NULL, NULL, ESP_HIDD_CONNECT_EVENT, &data);
    configure_hid();
    assert(ble_hid_pointer_report(pointer));
    assert(input_pump(0));
    assert(sent == 5 && ids[4] == 2);
    /* High-rate input only queues; it never calls the synchronous transport
     * on this callback stack. Overflow releases both devices before recovery. */
    sent = 0;
    for (unsigned i=0; i<INPUT_QUEUE_LENGTH+1; i++) assert(ble_hid_pointer_report(pointer));
    assert(sent == 0);
    assert(input_pump(0) && input_pump(0) && input_pump(0));
    assert(sent == 3 && ids[0] == 1 && ids[1] == 2 && ids[2] == 2);
    for (unsigned i=0;i<sizes[0];i++) assert(reports[0][i]==0);
    for (unsigned i=0;i<sizes[1];i++) assert(reports[1][i]==0);
    assert(!input_pump(0));
    /* A worker that already dequeued a frame also checks generation at send. */
    assert(transmit_input_generation(2,pointer,7,false,s_input_generation-1) == ESP_ERR_INVALID_STATE);
    assert(sent==3);
    /* Backlogged motion is merged, but keys and button releases keep order. */
    sent=0;
    pointer[5]=2;
    assert(ble_hid_pointer_report(pointer));
    assert(ble_hid_pointer_report(pointer));
    ble_hid_keyboard_report(keys);
    uint8_t mouse_release[7]={0};
    assert(ble_hid_pointer_report(mouse_release));
    assert(input_pump(0));
    assert(sent==1 && reports[0][1]==8 && reports[0][3]==0xfe && reports[0][5]==4);
    assert(input_pump(0) && ids[1]==1);
    assert(input_pump(0) && ids[2]==2 && reports[2][0]==0);
    assert(!input_pump(0));
    /* Never advertise the default public identity before the saved startup
     * slot is selected: a fast Mac A must not capture a boot intended for B. */
    s_slot_selected=false; s_connected=false; s_advertising=false; s_adv_starting=false;
    s_profile_started=s_adv_data_ready=s_scan_rsp_ready=s_identity_ready=true;
    maybe_start_advertising(); radio_maintenance_step();
    assert(!s_adv_starting && !s_radio_owned);
    /* Reproduce the radio conflict: upstream open owns the controller while
     * Mac B needs a random advertising identity. Switching must wait. */
    s_connected = s_authenticated = false;
    s_advertising = s_adv_starting = false;
    s_profile_started = s_adv_data_ready = true;
    assert(bridge_hid_radio_try_lock());
    assert(ble_hid_switch_slot(1) == ESP_OK);
    radio_maintenance_step();
    assert(s_identity_requested && !s_radio_owned && !s_adv_starting);
    bridge_hid_radio_unlock();
    radio_maintenance_step();
    assert(!s_identity_requested && s_radio_owned && !s_identity_ready);
    gap.set_rand_addr_cmpl.status = ESP_BT_STATUS_SUCCESS;
    ble_gap_cb(ESP_GAP_BLE_SET_STATIC_RAND_ADDR_EVT, &gap);
    gap.scan_rsp_data_cmpl.status = ESP_BT_STATUS_SUCCESS;
    ble_gap_cb(ESP_GAP_BLE_SCAN_RSP_DATA_SET_COMPLETE_EVT, &gap);
    assert(s_adv_starting);
    gap.adv_start_cmpl.status = 1;
    ble_gap_cb(ESP_GAP_BLE_ADV_START_COMPLETE_EVT, &gap);
    assert(!s_advertising && !s_adv_starting);
    radio_maintenance_step();
    assert(s_adv_starting); /* failure recovers without another button press */
    gap.adv_start_cmpl.status = ESP_BT_STATUS_SUCCESS;
    ble_gap_cb(ESP_GAP_BLE_ADV_START_COMPLETE_EVT, &gap);
    radio_maintenance_step();
    assert(s_advertising && !s_radio_owned);
    /* Changing identity while advertising first waits for STOP completion. */
    assert(ble_hid_switch_slot(0) == ESP_OK);
    radio_maintenance_step();
    assert(s_adv_stopping && s_identity_requested);
    ble_gap_cb(ESP_GAP_BLE_ADV_STOP_COMPLETE_EVT, &gap);
    radio_maintenance_step();
    assert(!s_adv_stopping && !s_identity_requested);
    puts("pointer_switch_test: release old host, block while switching, resume authenticated host passed");
}
