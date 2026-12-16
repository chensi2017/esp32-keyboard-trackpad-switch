#pragma once
#include <stdbool.h>
#include "esp_err.h"
esp_err_t local_control_start(void);
/* Nonblocking request from an HID event callback. Switching runs on control_task. */
bool local_control_request_switch(void);
