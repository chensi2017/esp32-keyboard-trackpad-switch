#include <string.h>
#include "mouse_report.h"

typedef struct { uint32_t page, size, count, id; int32_t minimum; } globals_t;
/* kind: 1 button, 2 X, 3 Y, 4 wheel, 5 consumer AC Pan */
bool mouse_layout_parse(mouse_layout_t *out, const uint8_t *map, size_t length)
{
    if (!out || !map) return false;
    memset(out, 0, sizeof(*out));
    globals_t g = {0}, stack[4]; unsigned depth = 0;
    uint32_t usages[32], low = 0, high = 0; unsigned used = 0;
    bool scope[8] = {0}; unsigned nesting = 0;
    for (size_t pos = 0; pos < length;) {
        uint8_t prefix = map[pos++];
        if (prefix == 0xfe) return false;
        unsigned bytes = prefix & 3; if (bytes == 3) bytes = 4;
        if (bytes > length - pos) return false;
        uint32_t value = 0;
        for (unsigned b = 0; b < bytes; b++) value |= (uint32_t)map[pos++] << (8*b);
        unsigned type = (prefix >> 2) & 3, tag = prefix >> 4;
        if (type == 1) {
            switch (tag) {
            case 0: g.page = value; break;
            case 1:
                g.minimum = bytes == 1 ? (int8_t)value : bytes == 2 ? (int16_t)value : (int32_t)value;
                break;
            case 7: g.size = value; break;
            case 8: if (!value || value > 255) return false; g.id = value; break;
            case 9: g.count = value; break;
            case 10: if (depth == 4) return false; stack[depth++] = g; break;
            case 11: if (!depth) return false; g = stack[--depth]; break;
            default: break;
            }
        } else if (type == 2) {
            uint32_t usage = bytes == 4 ? value : (g.page << 16) | value;
            if (tag == 0) { if (used == 32) return false; usages[used++] = usage; }
            else if (tag == 1) low = usage;
            else if (tag == 2) high = usage;
        } else if (type == 0) {
            if (tag == 10) {
                if (nesting == 8) return false;
                scope[nesting] = (nesting && scope[nesting-1]) ||
                                 (used && usages[0] == 0x10002);
                nesting++;
            } else if (tag == 12) {
                if (!nesting) return false;
                nesting--;
            } else if (tag == 8) {
                if (g.size > 32 || g.count > 256 || g.size * g.count > 8192 ||
                    out->bits[g.id] + g.size * g.count > 8192) return false;
                bool active = nesting && scope[nesting-1] && !(value & 1) && (value & 2);
                for (unsigned i = 0; active && i < g.count; i++) {
                    uint32_t usage = i < used ? usages[i] :
                        (low && high >= low && i <= high-low ? low+i : 0);
                    unsigned kind = 0, button = 0;
                    if ((usage >> 16) == 9 && (usage & 0xffff) >= 1 && (usage & 0xffff) <= 5) {
                        kind = 1; button = (usage & 0xffff)-1;
                    } else if (value & 4) {
                        if (usage == 0x10030) kind = 2;
                        else if (usage == 0x10031) kind = 3;
                        else if (usage == 0x10038) kind = 4;
                        else if (usage == 0xc0238) kind = 5;
                    }
                    if (kind && g.size) {
                        if (out->count == MOUSE_FIELDS) return false;
                        out->fields[out->count++] = (mouse_field_t){
                            .bit=out->bits[g.id]+i*g.size, .id=g.id, .width=g.size,
                            .kind=kind, .button=button, .signed_value=g.minimum < 0};
                    }
                }
                out->bits[g.id] += g.size * g.count;
            }
            used = 0; low = high = 0;
        }
    }
    bool x = false, y = false;
    for (unsigned i = 0; i < out->count; i++) {
        x |= out->fields[i].kind == 2; y |= out->fields[i].kind == 3;
    }
    return !nesting && !depth && x && y;
}
static int16_t clamp16(int64_t x) { return x < -32767 ? -32767 : x > 32767 ? 32767 : x; }
static int8_t clamp8(int64_t x) { return x < -127 ? -127 : x > 127 ? 127 : x; }
bool mouse_report_decode(const mouse_layout_t *layout, uint8_t id,
                         const uint8_t *data, size_t length, pointer_report_t *out)
{
    if (!layout || !data || !out || !layout->bits[id] || length < (layout->bits[id]+7u)/8u) return false;
    memset(out, 0, sizeof(*out)); bool found = false;
    for (unsigned i = 0; i < layout->count; i++) {
        const mouse_field_t *f = &layout->fields[i]; if (f->id != id) continue;
        uint32_t raw = 0;
        for (unsigned b = 0; b < f->width; b++) raw |= ((data[(f->bit+b)/8] >> ((f->bit+b)%8)) & 1u) << b;
        int64_t v = raw;
        if (f->signed_value && (raw & (1u << (f->width-1)))) v -= (INT64_C(1) << f->width);
        if (f->kind == 1 && v) out->buttons |= 1u << f->button;
        else if (f->kind == 2) out->dx = clamp16(v);
        else if (f->kind == 3) out->dy = clamp16(v);
        else if (f->kind == 4) out->wheel = clamp8(v);
        else if (f->kind == 5) out->pan = clamp8(v);
        found = true;
    }
    return found;
}
