#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "hid_open.h"
#include <stdatomic.h>

/* ESP-IDF BLE HID discovery shares a read buffer and completion semaphore. */
static SemaphoreHandle_t ble_discovery_lock;
static atomic_bool radio_paused;
bool bridge_hid_radio_is_paused(void) { return atomic_load(&radio_paused); }
void bridge_hid_radio_pause(bool paused) { atomic_store(&radio_paused, paused); }
bool bridge_hid_radio_try_lock(void)
{ return ble_discovery_lock && xSemaphoreTake(ble_discovery_lock, 0) == pdTRUE; }
void bridge_hid_radio_unlock(void) { xSemaphoreGive(ble_discovery_lock); }
esp_err_t bridge_hid_open_init(void)
{
    if (!ble_discovery_lock) ble_discovery_lock = xSemaphoreCreateMutex();
    return ble_discovery_lock ? ESP_OK : ESP_ERR_NO_MEM;
}
esp_hidh_dev_t *bridge_hid_open(uint8_t *bda, esp_hid_transport_t transport, uint8_t address_type)
{
    if (transport == ESP_HID_TRANSPORT_BLE && !ble_discovery_lock) return NULL;
    if (transport == ESP_HID_TRANSPORT_BLE) xSemaphoreTake(ble_discovery_lock, portMAX_DELAY);
    if (transport == ESP_HID_TRANSPORT_BLE && atomic_load(&radio_paused)) {
        xSemaphoreGive(ble_discovery_lock);
        return NULL;
    }
    esp_hidh_dev_t *dev = esp_hidh_dev_open(bda, transport, address_type);
    if (transport == ESP_HID_TRANSPORT_BLE) xSemaphoreGive(ble_discovery_lock);
    return dev;
}
