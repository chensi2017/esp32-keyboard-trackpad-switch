#pragma once
#include "pointer_report.h"
/* Bounded HID descriptor layout; offsets exclude the Report ID byte, as in HOGP. */
#define MOUSE_FIELDS 24
typedef struct {
    uint16_t bit;
    uint8_t id, width, kind, button;
    bool signed_value;
} mouse_field_t;
typedef struct {
    mouse_field_t fields[MOUSE_FIELDS];
    unsigned count;
    uint16_t bits[256];
} mouse_layout_t;
bool mouse_layout_parse(mouse_layout_t *out, const uint8_t *map, size_t length);
bool mouse_report_decode(const mouse_layout_t *layout, uint8_t id,
                         const uint8_t *data, size_t length, pointer_report_t *out);
