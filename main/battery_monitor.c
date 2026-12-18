#include <string.h>
#include <stdio.h>
#include <inttypes.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "battery_monitor.h"
#include "hid_open.h"

#define POLL_MS 60000u
#define RETRY_MS 10000u
#define READ_TIMEOUT_MS 2000u
#define STALE_MS 180000u
static const char *TAG="battery";
typedef struct {
    battery_snapshot_t value;
    uint8_t bda[6];
    bool ble, requested;
    uint32_t generation, due_ms;
    uint16_t conn_id, handle;
    esp_gatt_if_t iface;
} peer_t;
typedef struct {
    bool used;
    uint8_t bda[6];
    uint16_t conn_id;
    esp_gatt_if_t iface;
} connection_t;
static peer_t peers[BATTERY_ROLE_COUNT];
static connection_t connections[4];
static SemaphoreHandle_t lock;
static struct {
    bool active, complete;
    battery_role_t role;
    uint32_t generation, deadline;
    uint16_t conn_id, handle;
    esp_gatt_if_t iface;
} operation;
/* Only the worker takes/gives the radio mutex; callbacks never wait for I/O. */
static bool radio_held;
static unsigned cursor;
static uint32_t now_ms(void) { return (uint32_t)(xTaskGetTickCount()*portTICK_PERIOD_MS); }
static bool due(uint32_t now,uint32_t time) { return (int32_t)(now-time)>=0; }
static const char *role_name(unsigned role) { return role==BATTERY_KEYBOARD?"keyboard":"mouse"; }
static const char *state_name(battery_state_t state)
{
    static const char *names[]={"unknown","waiting","reading","ok","unsupported","read_failed","disconnected"};
    return state<=BATTERY_DISCONNECTED?names[state]:"unknown";
}
static void sample_locked(peer_t *peer,const uint8_t *data,size_t length,bool notify)
{
    if (!data || length!=1 || data[0]>100) {
        peer->value.state=BATTERY_ERROR;
        return;
    }
    peer->value.percent=data[0];peer->value.valid=true;peer->value.state=BATTERY_OK;
    peer->value.updated_ms=now_ms();peer->value.from_notification=notify;
    ESP_LOGI(TAG,"BATTERY %s level=%u%% source=%s",role_name(peer-peers),data[0],notify?"notify":"read");
}
void battery_monitor_attach(battery_role_t role,const uint8_t *bda,const char *name,bool ble)
{
    if (!lock || role>=BATTERY_ROLE_COUNT || !bda) return;
    xSemaphoreTake(lock,portMAX_DELAY);
    peer_t *p=&peers[role];
    bool same=!memcmp(p->bda,bda,6);
    uint32_t gen=p->generation+1;
    battery_snapshot_t old=p->value;
    memset(p,0,sizeof(*p));p->generation=gen;
    if (same) p->value=old;
    memcpy(p->bda,bda,6);p->ble=ble;p->value.connected=true;
    p->value.state=ble?BATTERY_WAITING:BATTERY_UNSUPPORTED;
    snprintf(p->value.name,sizeof(p->value.name),"%s",name?name:"");
    p->conn_id=UINT16_MAX;p->iface=ESP_GATT_IF_NONE;
    for(unsigned i=0;i<4;i++) if(connections[i].used && !memcmp(connections[i].bda,bda,6)) {
        p->conn_id=connections[i].conn_id;p->iface=connections[i].iface;break;
    }
    p->requested=ble;p->due_ms=now_ms();
    xSemaphoreGive(lock);
}
void battery_monitor_detach(battery_role_t role)
{
    if (!lock || role>=BATTERY_ROLE_COUNT) return;
    xSemaphoreTake(lock,portMAX_DELAY);
    peers[role].value.connected=false;peers[role].value.state=BATTERY_DISCONNECTED;
    peers[role].requested=false;peers[role].generation++;
    if(operation.active && operation.role==role) operation.complete=true;
    xSemaphoreGive(lock);
}
void battery_monitor_refresh(void)
{
    if(!lock) return;
    xSemaphoreTake(lock,portMAX_DELAY);
    for(unsigned r=0;r<BATTERY_ROLE_COUNT;r++)
        if(peers[r].value.connected && peers[r].ble) peers[r].requested=true;
    xSemaphoreGive(lock);
}
void battery_monitor_snapshot(battery_role_t role,battery_snapshot_t *out)
{
    if(!out) return;
    memset(out,0,sizeof(*out));
    if(!lock || role>=BATTERY_ROLE_COUNT) return;
    xSemaphoreTake(lock,portMAX_DELAY);
    *out=peers[role].value;
    out->age_ms=out->valid?(uint32_t)(now_ms()-out->updated_ms):0;
    out->stale=out->valid && (!out->connected || out->age_ms>STALE_MS);
    xSemaphoreGive(lock);
}
void battery_monitor_log_status(void)
{
    for(unsigned r=0;r<BATTERY_ROLE_COUNT;r++) {
        battery_snapshot_t v;battery_monitor_snapshot(r,&v);
        if(v.valid) ESP_LOGI(TAG,"BATTERY %s level=%u%% state=%s connected=%d stale=%d age_ms=%" PRIu32 " updated_ms=%" PRIu32 " source=%s",
            role_name(r),v.percent,state_name(v.state),v.connected,v.stale,v.age_ms,v.updated_ms,v.from_notification?"notify":"read");
        else ESP_LOGI(TAG,"BATTERY %s level=unknown state=%s connected=%d",role_name(r),state_name(v.state),v.connected);
    }
}
bool battery_monitor_gattc_event(esp_gattc_cb_event_t event,esp_gatt_if_t iface,esp_ble_gattc_cb_param_t *param)
{
    if(!lock || !param) return false;
    xSemaphoreTake(lock,portMAX_DELAY);
    if(event==ESP_GATTC_OPEN_EVT && param->open.status==ESP_GATT_OK) {
        unsigned chosen=0;
        for(unsigned i=0;i<4;i++) {
            if(connections[i].used && !memcmp(connections[i].bda,param->open.remote_bda,6)) {chosen=i;break;}
            if(!connections[i].used) chosen=i;
        }
        connections[chosen].used=true;connections[chosen].iface=iface;
        connections[chosen].conn_id=param->open.conn_id;
        memcpy(connections[chosen].bda,param->open.remote_bda,6);
    } else if(event==ESP_GATTC_CLOSE_EVT) {
        for(unsigned i=0;i<4;i++) if(connections[i].used && connections[i].conn_id==param->close.conn_id &&
            !memcmp(connections[i].bda,param->close.remote_bda,6)) connections[i].used=false;
        for(unsigned r=0;r<BATTERY_ROLE_COUNT;r++) if(peers[r].value.connected && peers[r].conn_id==param->close.conn_id &&
            !memcmp(peers[r].bda,param->close.remote_bda,6)) {
            peers[r].value.connected=false;peers[r].value.state=BATTERY_DISCONNECTED;
            peers[r].requested=false;peers[r].generation++;
            if(operation.active && operation.role==r) operation.complete=true;
        }
    }
    bool consumed=false;
    if(event==ESP_GATTC_READ_CHAR_EVT || event==ESP_GATTC_NOTIFY_EVT) {
        bool notify=event==ESP_GATTC_NOTIFY_EVT;
        uint16_t conn=notify?param->notify.conn_id:param->read.conn_id;
        uint16_t handle=notify?param->notify.handle:param->read.handle;
        /* Consume late completions of our read as well: forwarding one into
         * esp_hidh would signal its shared discovery semaphore incorrectly. */
        bool owned=!notify && operation.active && operation.iface==iface && operation.conn_id==conn && operation.handle==handle;
        for(unsigned r=0;r<BATTERY_ROLE_COUNT;r++) {
            peer_t *p=&peers[r];
            if(p->iface==iface && p->conn_id==conn && p->handle && p->handle==handle) {
                consumed=true;
                bool current=!owned || (operation.role==r && operation.generation==p->generation);
                if(current && p->value.connected) {
                    if(notify || param->read.status==ESP_GATT_OK)
                        sample_locked(p,notify?param->notify.value:param->read.value,
                                      notify?param->notify.value_len:param->read.value_len,notify);
                    else {p->value.state=BATTERY_ERROR;p->due_ms=now_ms()+RETRY_MS;}
                }
            }
        }
        if(owned) {operation.complete=true;consumed=true;}
    }
    xSemaphoreGive(lock);
    return consumed;
}
static void battery_step(uint32_t now)
{
    if(radio_held) {
        xSemaphoreTake(lock,portMAX_DELAY);
        bool complete=operation.complete;
        bool timeout=due(now,operation.deadline);
        if(!complete && timeout) {
            peer_t *p=&peers[operation.role];
            if(p->generation==operation.generation && p->value.connected) {
                p->value.state=BATTERY_ERROR;p->due_ms=now+RETRY_MS;
                ESP_LOGW(TAG,"BATTERY %s read timed out",role_name(operation.role));
            }
        }
        bool finish=complete || timeout;
        if(finish) operation.active=false;
        xSemaphoreGive(lock);
        if(!finish) return;
        radio_held=false;bridge_hid_radio_unlock();
    }
    if(bridge_hid_radio_is_paused()) return;
    for(unsigned n=0;n<BATTERY_ROLE_COUNT;n++) {
        unsigned r=(cursor+n)%BATTERY_ROLE_COUNT;
        xSemaphoreTake(lock,portMAX_DELAY);
        peer_t copy=peers[r];
        bool wanted=copy.value.connected && copy.ble && copy.conn_id!=UINT16_MAX &&
            (copy.requested || (copy.value.state!=BATTERY_UNSUPPORTED && due(now,copy.due_ms)));
        xSemaphoreGive(lock);
        if(!wanted) continue;
        if(!bridge_hid_radio_try_lock()) return;
        /* Gate may have changed while obtaining the radio lock. */
        if(bridge_hid_radio_is_paused()) {bridge_hid_radio_unlock();return;}
        uint16_t handle=copy.handle;
        battery_state_t failed=BATTERY_UNKNOWN;
        if(!handle) {
            esp_bt_uuid_t uuid={.len=ESP_UUID_LEN_16,.uuid.uuid16=ESP_GATT_UUID_BATTERY_SERVICE_SVC};
            esp_gattc_service_elem_t service;uint16_t count=1;
            esp_gatt_status_t status=esp_ble_gattc_get_service(copy.iface,copy.conn_id,&uuid,&service,&count,0);
            if(status!=ESP_GATT_OK) failed=BATTERY_ERROR;
            else if(!count) failed=BATTERY_UNSUPPORTED;
            else {
                uuid.uuid.uuid16=ESP_GATT_UUID_BATTERY_LEVEL;
                esp_gattc_char_elem_t ch;count=1;
                status=esp_ble_gattc_get_char_by_uuid(copy.iface,copy.conn_id,service.start_handle,service.end_handle,uuid,&ch,&count);
                if(status!=ESP_GATT_OK) failed=BATTERY_ERROR;
                else if(!count) failed=BATTERY_UNSUPPORTED;
                else handle=ch.char_handle;
            }
        }
        xSemaphoreTake(lock,portMAX_DELAY);
        peer_t *p=&peers[r];
        if(!p->value.connected || p->generation!=copy.generation) {
            xSemaphoreGive(lock);bridge_hid_radio_unlock();return;
        }
        p->requested=false;p->due_ms=now+(failed==BATTERY_ERROR?RETRY_MS:POLL_MS);
        if(failed!=BATTERY_UNKNOWN) {
            p->value.state=failed;
            xSemaphoreGive(lock);bridge_hid_radio_unlock();cursor=(r+1)%BATTERY_ROLE_COUNT;
            ESP_LOGW(TAG,"BATTERY %s state=%s",role_name(r),state_name(failed));return;
        }
        p->handle=handle;p->value.state=BATTERY_READING;
        operation.active=true;operation.complete=false;operation.role=r;
        operation.generation=p->generation;operation.conn_id=p->conn_id;operation.iface=p->iface;
        operation.handle=handle;operation.deadline=now+READ_TIMEOUT_MS;
        xSemaphoreGive(lock);
        radio_held=true;cursor=(r+1)%BATTERY_ROLE_COUNT;
        if(esp_ble_gattc_read_char(copy.iface,copy.conn_id,handle,ESP_GATT_AUTH_REQ_NO_MITM)!=ESP_OK) {
            xSemaphoreTake(lock,portMAX_DELAY);
            operation.complete=true;p->value.state=BATTERY_ERROR;p->due_ms=now+RETRY_MS;
            xSemaphoreGive(lock);
        }
        return;
    }
}
static void battery_task(void *arg)
{
    (void)arg;
    for(;;) {battery_step(now_ms());vTaskDelay(pdMS_TO_TICKS(50));}
}
esp_err_t battery_monitor_init(void)
{
    if(lock) return ESP_OK;
    lock=xSemaphoreCreateMutex();
    if(!lock) return ESP_ERR_NO_MEM;
    return xTaskCreate(battery_task,"upstream_battery",3072,NULL,4,NULL)==pdPASS?ESP_OK:ESP_ERR_NO_MEM;
}
