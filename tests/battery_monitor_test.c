#define TEST_BATTERY_CLOCK
#include <assert.h>
#include "../main/battery_monitor.c"
static bool busy,paused;
bool bridge_hid_radio_is_paused(void){return paused;}
bool bridge_hid_radio_try_lock(void){if(busy)return false;busy=true;return true;}
void bridge_hid_radio_unlock(void){assert(busy);busy=false;}
static void attach(unsigned role,unsigned conn)
{
 uint8_t bda[6]={1,2,3,4,5,conn};esp_ble_gattc_cb_param_t p={0};
 p.open.conn_id=conn;memcpy(p.open.remote_bda,bda,6);
 assert(!battery_monitor_gattc_event(ESP_GATTC_OPEN_EVT,1,&p));
 battery_monitor_attach(role,bda,"test",true);
}
static void read_level(unsigned conn,unsigned value)
{
 uint8_t v=value;esp_ble_gattc_cb_param_t p={0};
 p.read.conn_id=conn;p.read.handle=conn==1?17:19;p.read.value=&v;p.read.value_len=1;
 assert(battery_monitor_gattc_event(ESP_GATTC_READ_CHAR_EVT,1,&p));
}
int main(void)
{
 assert(battery_monitor_init()==ESP_OK);attach(0,1);attach(1,2);
 battery_snapshot_t a,b;battery_monitor_snapshot(0,&a);assert(!a.valid);
 paused=true;battery_step(0);assert(!mock_reads);paused=false;
 battery_step(0);assert(busy&&mock_read_conn==1);
 mock_battery_ticks=10;read_level(1,0);battery_step(10);
 assert(busy&&mock_read_conn==2);read_level(2,87);battery_step(20);assert(!busy);
 battery_monitor_snapshot(0,&a);battery_monitor_snapshot(1,&b);
 assert(a.valid&&a.percent==0&&b.valid&&b.percent==87);
 read_level(2,255);battery_monitor_snapshot(1,&b);assert(b.state==BATTERY_ERROR&&b.percent==87);
 battery_monitor_refresh();battery_step(100);assert(busy);
 battery_step(2101);assert(!busy || operation.role==1);
 read_level(1,42);battery_monitor_snapshot(0,&a);assert(a.percent==42); /* late read consumed */
 battery_monitor_detach(0);mock_battery_ticks=200000;battery_monitor_snapshot(0,&a);
 assert(!a.connected&&a.valid&&a.stale);
 battery_monitor_detach(1);battery_step(2102);
 attach(0,3);battery_step(3000);battery_monitor_snapshot(0,&a);
 assert(!a.valid&&a.state==BATTERY_UNSUPPORTED);
 puts("battery_monitor_test: independent levels, zero, validation, timeout, late read, disconnect and unsupported passed");
}
