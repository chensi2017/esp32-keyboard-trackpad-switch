#pragma once
#include "esp_hidh.h"
esp_err_t bridge_hid_open_init(void);
esp_hidh_dev_t *bridge_hid_open(uint8_t *bda, esp_hid_transport_t transport, uint8_t address_type);

/* Advertising identity changes and central connection establishment share
 * controller state. Pause new opens, then try the same lock from a worker. */
void bridge_hid_radio_pause(bool paused);
bool bridge_hid_radio_try_lock(void);
void bridge_hid_radio_unlock(void);

bool bridge_hid_radio_is_paused(void);
