#include "hid_mouse.h"
#include <string.h>

enum { PAGE_DESKTOP = 1, PAGE_BUTTON = 9, USAGE_MOUSE = 2, USAGE_X = 0x30, USAGE_Y = 0x31, USAGE_WHEEL = 0x38 };
enum { MAX_USAGES = 16, MAX_STACK = 4, MAX_REPORTS = 16 };

typedef struct {
    uint32_t page, size, count;
    int32_t logical_min;
    uint8_t id;
} globals;

static uint16_t *report_bits(uint16_t bits[MAX_REPORTS], uint8_t ids[MAX_REPORTS], uint8_t id)
{
    // Slot 0 holds the reports without an ID.
    if (!id) return &bits[0];
    for (int i = 1; i < MAX_REPORTS; ++i) {
        if (ids[i] == id) return &bits[i];
        if (!ids[i]) {
            ids[i] = id;
            return &bits[i];
        }
    }
    return NULL;
}

bool hid_mouse_parse(const uint8_t *d, size_t length, hid_mouse_layout *out)
{
    memset(out, 0, sizeof(*out));
    globals g = {0}, stack[MAX_STACK];
    int depth = 0, collection = 0, mouse_level = 0;
    uint32_t usages[MAX_USAGES], usage_min = 0, usage_max = 0;
    int nusages = 0;
    bool range = false;
    uint16_t bits[MAX_REPORTS] = {0};
    uint8_t ids[MAX_REPORTS] = {0};

    for (size_t i = 0; i < length;) {
        const uint8_t item = d[i++];
        if (item == 0xfe) {  // long item: skip
            if (i >= length) return false;
            i += 2u + d[i];
            continue;
        }
        const unsigned bytes = (item & 3) == 3 ? 4 : item & 3;
        if (i + bytes > length) return false;
        uint32_t value = 0;
        for (unsigned b = 0; b < bytes; ++b) value |= (uint32_t)d[i + b] << (8 * b);
        const int32_t signed_value = bytes == 1 ? (int8_t)value : bytes == 2 ? (int16_t)value : (int32_t)value;
        i += bytes;

        switch (item & 0xfc) {
        case 0x04: g.page = value; break;
        case 0x14: g.logical_min = signed_value; break;
        case 0x74: g.size = value; break;
        case 0x94: g.count = value; break;
        case 0x84: g.id = value; out->uses_ids = true; break;
        case 0xa4: if (depth == MAX_STACK) return false; stack[depth++] = g; break;
        case 0xb4: if (!depth) return false; g = stack[--depth]; break;
        case 0x08:
            // A 4-byte usage carries its own page.
            if (nusages < MAX_USAGES) usages[nusages++] = bytes == 4 ? value : g.page << 16 | value;
            break;
        case 0x18: usage_min = bytes == 4 ? value : g.page << 16 | value; range = true; break;
        case 0x28: usage_max = bytes == 4 ? value : g.page << 16 | value; range = true; break;
        case 0xa0:
            ++collection;
            if (value == 1 && nusages && usages[0] == (PAGE_DESKTOP << 16 | USAGE_MOUSE) && !mouse_level)
                mouse_level = collection;
            nusages = 0;
            range = false;
            break;
        case 0xc0:
            if (!collection) return false;
            if (collection == mouse_level) {
                if (out->x.present && out->y.present) return true;  // the first mouse is the one we want
                mouse_level = 0;
            }
            --collection;
            nusages = 0;
            range = false;
            break;
        case 0x80: {  // input
            uint16_t *offset = report_bits(bits, ids, g.id);
            if (!offset || g.size > 32 || g.count > 1024) return false;
            const bool variable = !(value & 1) && (value & 2);
            const bool relative = value & 4;
            for (uint32_t n = 0; n < g.count; ++n, *offset += g.size) {
                if (!mouse_level || !variable || !g.size) continue;
                uint32_t usage = 0;
                if (range) usage = usage_min + n <= usage_max ? usage_min + n : 0;
                else if (nusages) usage = usages[n < (uint32_t)nusages ? n : (uint32_t)nusages - 1];
                const uint32_t page = usage >> 16, id = usage & 0xffff;
                hid_mouse_field *field = NULL;
                if (page == PAGE_DESKTOP && relative) {
                    if (id == USAGE_X) field = &out->x;
                    else if (id == USAGE_Y) field = &out->y;
                    else if (id == USAGE_WHEEL) field = &out->wheel;
                } else if (page == PAGE_BUTTON && id >= 1 && id <= HID_MOUSE_BUTTONS) {
                    field = &out->button[id - 1];
                }
                if (field && !field->present)
                    *field = (hid_mouse_field){.present = true, .is_signed = g.logical_min < 0,
                                               .report_id = g.id, .size = g.size, .bit = *offset};
            }
            nusages = 0;
            range = false;
            break;
        }
        case 0x90: case 0xb0:  // output, feature
            nusages = 0;
            range = false;
            break;
        default: break;
        }
    }
    return out->x.present && out->y.present;
}

static bool extract(const hid_mouse_field *f, uint8_t id, const uint8_t *data, size_t length, int32_t *out)
{
    if (!f->present || f->report_id != id || (size_t)f->bit + f->size > length * 8) return false;
    uint32_t value = 0;
    for (unsigned i = 0; i < f->size; ++i) {
        const unsigned bit = f->bit + i;
        value |= (uint32_t)(data[bit >> 3] >> (bit & 7) & 1) << i;
    }
    if (f->is_signed && f->size < 32 && value >> (f->size - 1) & 1) value |= ~0u << f->size;
    *out = (int32_t)value;
    return true;
}

bool hid_mouse_decode(const hid_mouse_layout *l, const uint8_t *report, size_t length, hid_mouse_state *state)
{
    uint8_t id = 0;
    if (l->uses_ids) {
        if (!length) return false;
        id = *report++;
        --length;
    }
    bool any = false;
    int32_t value;
    state->dx = state->dy = state->wheel = 0;
    if (extract(&l->x, id, report, length, &value)) { state->dx = value; any = true; }
    if (extract(&l->y, id, report, length, &value)) { state->dy = value; any = true; }
    if (extract(&l->wheel, id, report, length, &value)) { state->wheel = value; any = true; }
    for (int i = 0; i < HID_MOUSE_BUTTONS; ++i) {
        if (!extract(&l->button[i], id, report, length, &value)) continue;
        any = true;
        if (value) state->buttons |= 1u << i;
        else state->buttons &= ~(1u << i);
    }
    return any;
}
