#define TEST_CAPTURE_HID
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../main/ble_hid.c"
static unsigned sent;
void test_capture_hid(size_t id,const uint8_t *data,size_t length)
{
    assert(id==1 || id==2);
    for(size_t i=0;i<length;i++) assert(data[i]==0);
    sent++;
}
static void connect_auth(void)
{
    esp_hidd_event_data_t e={0};
    hidd_cb(NULL,NULL,ESP_HIDD_CONNECT_EVENT,&e);
    esp_ble_gap_cb_param_t g={0};g.ble_security.auth_cmpl.success=true;
    ble_gap_cb(ESP_GAP_BLE_AUTH_CMPL_EVT,&g);
}
static void disconnect(void)
{
    esp_hidd_event_data_t e={0};hidd_cb(NULL,NULL,ESP_HIDD_DISCONNECT_EVENT,&e);
}
static void led_setup(void)
{
    uint8_t led=0;esp_hidd_event_data_t e={0};
    e.output.report_id=1;e.output.data=&led;e.output.length=1;
    hidd_cb(NULL,NULL,ESP_HIDD_OUTPUT_EVENT,&e);
}
int main(void)
{
    assert(ble_hid_init()==ESP_OK);
    connect_auth();
    uint8_t mouse[7]={0};
    assert(s_authenticated && !s_input_ready && !ble_hid_pointer_report(mouse));
    assert(!input_pump(0)); /* auth alone must not flood an unconfigured host */
    s_conn_id=7;s_input_ccc[1]=101;s_input_ccc[2]=102;
    uint8_t enabled[2]={1,0};esp_ble_gatts_cb_param_t w={0};
    w.write.value=enabled;w.write.len=2;w.write.handle=101;w.write.conn_id=6;
    gatts_cb(ESP_GATTS_WRITE_EVT,1,&w);
    assert(s_subscription_mask==0); /* ignore another connection */
    w.write.conn_id=7;gatts_cb(ESP_GATTS_WRITE_EVT,1,&w);
    assert(s_subscription_mask==1 && !s_input_ready);
    w.write.handle=102;gatts_cb(ESP_GATTS_WRITE_EVT,1,&w);
    assert(s_subscription_mask==3 && s_input_ready);
    assert(input_pump(0) && input_pump(0) && sent==2 && !input_pump(0));
    disconnect();connect_auth();
    assert(!s_input_ready && s_subscription_mask==0 && !ble_hid_pointer_report(mouse));
    /* A new Mac cannot inherit the old Mac's readiness. A stalled HID setup
     * reconnects the same target instead of requiring A -> B manually. */
    s_connected_ms=s_authenticated_ms=100;
    link_health_step(5099);assert(s_auto_recoveries==0);
    link_health_step(5100);assert(s_auto_recoveries==1 && s_input_suspended);
    disconnect();connect_auth();led_setup();
    assert(s_input_ready && input_pump(0) && input_pump(0));
    /* Persistent send errors cause recovery; a short cleared burst does not. */
    s_error_window=8;s_first_error_ms=0;s_last_error_ms=1500;s_last_success_ms=0;
    link_health_step(1600);assert(s_auto_recoveries==2 && !s_input_ready);
    disconnect();connect_auth();led_setup();while(input_pump(0)){}
    s_error_window=8;s_first_error_ms=0;s_last_error_ms=100;s_last_success_ms=500;
    link_health_step(1600);assert(s_auto_recoveries==2 && s_error_window==0);
    s_recovery_streak=3;s_hid_configured=s_input_ready=false;s_connected_ms=2000;
    link_health_step(8000);assert(s_auto_recoveries==2); /* bounded retries */
    assert(ble_hid_switch_slot(1)==ESP_OK && s_recovery_streak==0);
    puts("hid_readiness_test: per-session setup, initial releases, bounded reconnect and congestion recovery passed");
}
