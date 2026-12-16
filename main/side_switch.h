#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* This MAUS emits one all-zero keyboard report (ID 2) per side-button
 * activation. The press itself is not delivered as a normal mouse button.
 * Only call this for the independently connected Maus@LOFREE device. */
typedef struct {
    bool fired;
    uint32_t opened_ms, last_ms;
} side_switch_t;
bool side_switch_report(side_switch_t *state, uint8_t id, const uint8_t *data,
                        size_t length, uint32_t now_ms);
