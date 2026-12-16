#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "pointer_report.h"

int main(void)
{
    /* Values follow the descriptor read from the actual 004c:0265 device:
     * 2 buttons + padding, signed X/Y, four constant bytes. */
    const uint8_t raw[] = {0xfd, 0x7f, 0x81, 0xaa, 0xbb, 0xcc, 0xdd};
    pointer_report_t event;
    assert(pointer_report_decode(2, raw, sizeof(raw), &event));
    assert(event.buttons == 1 && event.dx == 127 && event.dy == -127);
    uint8_t out[7];
    pointer_report_encode(&event, out);
    const uint8_t expected[] = {1, 127, 0, 0x81, 0xff, 0, 0};
    assert(memcmp(out, expected, sizeof(out)) == 0);
    const uint8_t release[] = {0, 0, 0};
    assert(pointer_report_decode(2, release, 3, &event));
    assert(!event.buttons && !event.dx && !event.dy);
    const uint8_t right[] = {2, 0xff, 1};
    assert(pointer_report_decode(2, right, 3, &event));
    assert(event.buttons == 2 && event.dx == -1 && event.dy == 1);
    assert(!pointer_report_decode(1, raw, 7, &event));
    assert(!pointer_report_decode(0x90, raw, 7, &event));
    for (size_t length = 0; length < 10; length++) {
        if (length != 3 && length != 7)
            assert(!pointer_report_decode(2, raw, length, &event));
    }
    assert(!pointer_report_decode(2, NULL, 7, &event));
    assert(!pointer_report_decode(2, raw, 7, NULL));
    puts("pointer_report_test: all tests passed");
}
