#pragma once
#include "esp_hidh.h"
esp_err_t bridge_hid_open_init(void);
esp_hidh_dev_t *bridge_hid_open(uint8_t *bda, esp_hid_transport_t transport, uint8_t address_type);
