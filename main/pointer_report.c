#include "pointer_report.h"

bool pointer_report_decode(uint16_t id, const uint8_t *data, size_t length,
                           pointer_report_t *out)
{
    if (!data || !out || id != 2 || (length != 7 && length != 3)) return false;
    out->wheel = out->pan = 0;
    out->buttons = data[0] & 3;
    out->dx = data[1] < 128 ? data[1] : (int16_t)data[1] - 256;
    out->dy = data[2] < 128 ? data[2] : (int16_t)data[2] - 256;
    return true;
}

void pointer_report_encode(const pointer_report_t *event, uint8_t out[7])
{
    uint16_t x = (uint16_t)event->dx;
    uint16_t y = (uint16_t)event->dy;
    out[0] = event->buttons & 31;
    out[1] = (uint8_t)x;
    out[2] = (uint8_t)(x >> 8);
    out[3] = (uint8_t)y;
    out[4] = (uint8_t)(y >> 8);
    out[5] = (uint8_t)event->wheel;
    out[6] = (uint8_t)event->pan;
}
