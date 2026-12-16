#include "side_switch.h"
bool side_switch_report(side_switch_t *s, uint8_t id, const uint8_t *data,
                        size_t length, uint32_t now_ms)
{
    if (!s || !data || id != 2 || length != 8) return false;
    for (unsigned i=0;i<8;i++) if (data[i]) return false;
    /* Ignore connection initialization and duplicate release notifications. */
    if ((uint32_t)(now_ms-s->opened_ms) < 500 ||
        (s->fired && (uint32_t)(now_ms-s->last_ms) < 700)) return false;
    s->fired = true; s->last_ms = now_ms;
    return true;
}
