#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "mouse_report.h"
/* A packed 12-bit relative mouse, five buttons, wheel, horizontal pan.
 * A second report belongs to a keyboard and must not become pointer input. */
static const uint8_t map[] = {
  0x05,1,0x09,2,0xa1,1,0x85,3,0x09,1,0xa1,0,
  0x05,9,0x19,1,0x29,5,0x15,0,0x25,1,0x75,1,0x95,5,0x81,2,
  0x75,3,0x95,1,0x81,3,
  0x05,1,0x09,0x30,0x09,0x31,0x16,0,0xf8,0x26,0xff,7,
  0x75,12,0x95,2,0x81,6,
  0x09,0x38,0x15,0x81,0x25,0x7f,0x75,8,0x95,1,0x81,6,
  0x05,0x0c,0x0a,0x38,2,0x81,6,0xc0,0xc0,
  0x05,1,0x09,6,0xa1,1,0x85,4,0x05,7,0x19,0,0x29,0x65,
  0x75,8,0x95,6,0x81,0,0xc0
};
int main(void)
{
    mouse_layout_t l; pointer_report_t e;
    assert(mouse_layout_parse(&l,map,sizeof(map)));
    uint8_t raw[] = {0x15,0xff,0x7f,0x80,0xff,2};
    assert(mouse_report_decode(&l,3,raw,sizeof(raw),&e));
    assert(e.buttons==0x15 && e.dx==-1 && e.dy==-2041 && e.wheel==-1 && e.pan==2);
    uint8_t out[7];pointer_report_encode(&e,out);
    assert(out[0]==0x15 && out[1]==0xff && out[2]==0xff && out[5]==0xff && out[6]==2);
    for(size_t n=0;n<sizeof(raw);n++) assert(!mouse_report_decode(&l,3,raw,n,&e));
    assert(!mouse_report_decode(&l,4,raw,sizeof(raw),&e));
    assert(!mouse_report_decode(&l,9,raw,sizeof(raw),&e));
    assert(!mouse_report_decode(&l,3,NULL,6,&e));
    assert(!mouse_layout_parse(&l,map,sizeof(map)-1));
    const uint8_t bad[]={0x05};assert(!mouse_layout_parse(&l,bad,sizeof(bad)));
    const uint8_t underflow[]={0xb4};assert(!mouse_layout_parse(&l,underflow,sizeof(underflow)));
    const uint8_t oversized[]={0x75,33,0x95,1,0x81,6};
    assert(!mouse_layout_parse(&l,oversized,sizeof(oversized)));
    /* An absolute pointer is unsuitable for this relative bridge. */
    uint8_t absolute[sizeof(map)];memcpy(absolute,map,sizeof(map));
    for(size_t n=0;n+1<sizeof(map);n++) if(absolute[n]==0x81&&absolute[n+1]==6) absolute[n+1]=2;
    assert(!mouse_layout_parse(&l,absolute,sizeof(absolute)));
    puts("mouse_report_test: packed axes, buttons, scroll, report isolation and malformed descriptors passed");
}
