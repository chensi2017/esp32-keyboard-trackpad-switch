#include <assert.h>
#include <stdio.h>
#include "side_switch.h"
int main(void)
{
    side_switch_t s = {.opened_ms=1000};
    const uint8_t release[8]={0};
    uint8_t other[8]={0};
    assert(!side_switch_report(&s,2,release,8,1100)); /* initialization */
    assert(!side_switch_report(&s,1,release,8,2000)); /* mouse movement/buttons */
    assert(!side_switch_report(&s,18,release,8,2000));
    assert(!side_switch_report(&s,2,release,7,2000));
    assert(!side_switch_report(&s,2,NULL,8,2000));
    for(unsigned i=0;i<8;i++) {
        other[i]=1;
        assert(!side_switch_report(&s,2,other,8,2000));
        other[i]=0;
    }
    /* Captured from the user's MAUS: ID 2, 8 zero bytes once per activation. */
    assert(side_switch_report(&s,2,release,8,2000));
    assert(!side_switch_report(&s,2,release,8,2001));
    assert(!side_switch_report(&s,2,release,8,2699));
    assert(side_switch_report(&s,2,release,8,2700));
    s.opened_ms=UINT32_MAX-2000;s.last_ms=UINT32_MAX-200;s.fired=true;
    assert(!side_switch_report(&s,2,release,8,100));
    assert(side_switch_report(&s,2,release,8,500));
    puts("side_switch_test: captured MAUS release, unrelated input, debounce, startup and clock wrap passed");
}
