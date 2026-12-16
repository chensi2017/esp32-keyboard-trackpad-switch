#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t buttons;
    int16_t dx;
    int16_t dy;
    int8_t wheel, pan;
} pointer_report_t;

/* Apple Magic Trackpad 2 (004c:0265), basic relative mode, Report ID 2.
 * The device's actual descriptor specifies two buttons, signed 8-bit X/Y,
 * and four constant bytes. Boot protocol omits those four bytes. */
bool pointer_report_decode(uint16_t id, const uint8_t *data, size_t length,
                           pointer_report_t *out);
void pointer_report_encode(const pointer_report_t *event, uint8_t out[7]);
