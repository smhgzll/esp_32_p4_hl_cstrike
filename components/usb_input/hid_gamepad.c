/* USB HID game controllers: report-descriptor parser and input-report decoder (see hid_gamepad.h).
 * Item format: HID 1.11, section 6.2.2. */
#include "hid_gamepad.h"

#include <stdio.h>
#include <string.h>

#define PAGE_DESKTOP 0x01
#define PAGE_SIM     0x02
#define PAGE_BUTTON  0x09

#define MAX_USAGES   32
#define MAX_IDS      16
#define STACK_DEPTH  4

typedef struct {
    uint16_t page;
    int32_t lmin, lmax_s;
    uint32_t lmax_u;
    uint32_t rsize, rcount;
    uint8_t rid;
} Globals;

typedef struct {
    uint32_t usage[MAX_USAGES];   /* the page in the high half when the item gave one, else 0 there */
    uint8_t has_page[MAX_USAGES];
    int n;
    uint32_t umin, umax;
    bool min_page, max_page, has_min, has_max;
} Locals;

typedef struct {
    uint8_t id;
    uint32_t bits;
} IdOffset;

static uint32_t full_usage(uint32_t u, bool has_page, uint16_t page)
{
    return has_page ? u : ((uint32_t)page << 16) | (u & 0xFFFF);
}

/* the usage of the k-th field of a main item, 0 for none */
static uint32_t local_usage(const Locals *lc, uint32_t k, uint16_t page)
{
    if (lc->n > 0) {
        int i = k < (uint32_t)lc->n ? (int)k : lc->n - 1;
        return full_usage(lc->usage[i], lc->has_page[i], page);
    }
    if (lc->has_min && lc->has_max) {
        uint32_t lo = full_usage(lc->umin, lc->min_page, page), hi = full_usage(lc->umax, lc->max_page, page);
        return lo + k <= hi ? lo + k : 0;
    }
    return 0;
}

static void set_field(HidField *f, const Globals *g, uint32_t bit)
{
    f->report_id = g->rid;
    f->bit = (uint16_t)bit;
    f->size = (uint8_t)g->rsize;
    f->min = g->lmin;
    /* a common descriptor bug: 0..255 written as a one-byte maximum, which reads as -1 */
    f->max = g->lmin >= 0 && g->lmax_s < g->lmin ? (int32_t)g->lmax_u : g->lmax_s;
}

static void classify(HidGamepadLayout *o, const Globals *g, uint32_t usage, uint32_t bit)
{
    uint16_t page = (uint16_t)(usage >> 16), id = (uint16_t)usage;
    if (page == PAGE_DESKTOP && id >= 0x30 && id <= 0x37) {
        int a = id - 0x30;
        if (!(o->axes & (1u << a))) {
            o->axes |= (uint8_t)(1u << a);
            set_field(&o->axis[a], g, bit);
        }
    } else if (page == PAGE_SIM && (id == 0xBB || id == 0xBA)) {   /* throttle, rudder */
        int a = !(o->axes & (1u << HGP_SLIDER)) && id == 0xBB ? HGP_SLIDER
              : !(o->axes & (1u << HGP_DIAL)) ? HGP_DIAL
              : !(o->axes & (1u << HGP_SLIDER)) ? HGP_SLIDER : -1;
        if (a >= 0) {
            o->axes |= (uint8_t)(1u << a);
            set_field(&o->axis[a], g, bit);
        }
    } else if (page == PAGE_DESKTOP && id == 0x39) {
        if (!o->has_hat) {
            o->has_hat = true;
            set_field(&o->hat, g, bit);
        }
    } else if (page == PAGE_DESKTOP && id >= 0x90 && id <= 0x93) {   /* D-pad up, down, right, left */
        int d = id - 0x90;
        if (!(o->dpad & (1u << d))) {
            o->dpad |= (uint8_t)(1u << d);
            set_field(&o->dpad_field[d], g, bit);
        }
    } else if (page == PAGE_BUTTON && id >= 1 && id <= HGP_MAX_BUTTONS) {
        int bn = id - 1;
        if (!(o->button_mask & (1u << bn))) {
            o->button_mask |= 1u << bn;
            set_field(&o->button[bn], g, bit);
            if (id > o->nbuttons)
                o->nbuttons = (uint8_t)id;
        }
    }
}

bool hid_gamepad_parse(const uint8_t *desc, size_t len, HidGamepadLayout *out)
{
    memset(out, 0, sizeof(*out));
    Globals g = {0}, stack[STACK_DEPTH];
    int sp = 0;
    Locals lc;
    memset(&lc, 0, sizeof(lc));
    IdOffset offs[MAX_IDS];
    int noffs = 0;
    int depth = 0, app_depth = -1;   /* the collection depth inside the controller's application collection */
    bool app_done = false;

    size_t i = 0;
    while (i < len) {
        uint8_t b = desc[i];
        if (b == 0xFE) {   /* long item: never used for these controls */
            if (i + 2 >= len)
                return false;
            i += 3 + (size_t)desc[i + 1];
            continue;
        }
        size_t n = (b & 3) == 3 ? 4 : (b & 3);
        if (i + 1 + n > len)
            return false;
        uint32_t u = 0;
        for (size_t k = 0; k < n; k++)
            u |= (uint32_t)desc[i + 1 + k] << (8 * k);
        int32_t s = n == 1 ? (int8_t)u : n == 2 ? (int16_t)u : (int32_t)u;
        int type = (b >> 2) & 3, tag = b >> 4;
        i += 1 + n;

        if (type == 1) {   /* global */
            switch (tag) {
            case 0x0: g.page = (uint16_t)u; break;
            case 0x1: g.lmin = s; break;
            case 0x2: g.lmax_s = s; g.lmax_u = u; break;
            case 0x7: g.rsize = u; break;
            case 0x8: g.rid = (uint8_t)u; out->uses_ids = true; break;
            case 0x9: g.rcount = u; break;
            case 0xA: if (sp < STACK_DEPTH) stack[sp++] = g; break;
            case 0xB: if (sp > 0) g = stack[--sp]; break;
            default: break;
            }
            continue;
        }
        if (type == 2) {   /* local */
            bool page = n == 4;
            if (tag == 0x0 && lc.n < MAX_USAGES) {
                lc.usage[lc.n] = u;
                lc.has_page[lc.n++] = page;
            } else if (tag == 0x1) {
                lc.umin = u;
                lc.min_page = page;
                lc.has_min = true;
            } else if (tag == 0x2) {
                lc.umax = u;
                lc.max_page = page;
                lc.has_max = true;
            }
            continue;
        }
        if (type != 0)
            continue;   /* reserved item type */

        /* main items */
        if (tag == 0xA) {   /* collection */
            uint32_t usage = local_usage(&lc, 0, g.page);
            if (app_depth < 0 && !app_done && u == 0x01 && (usage >> 16) == PAGE_DESKTOP &&
                ((usage & 0xFFFF) == 0x04 || (usage & 0xFFFF) == 0x05 || (usage & 0xFFFF) == 0x08)) {
                app_depth = depth + 1;
                out->usage = (uint16_t)usage;
            }
            depth++;
        } else if (tag == 0xC) {   /* end collection */
            if (depth == app_depth) {
                app_depth = -1;
                app_done = true;
            }
            if (depth > 0)
                depth--;
        } else if (tag == 0x8) {   /* input */
            int k;
            for (k = 0; k < noffs && offs[k].id != g.rid; k++)
                ;
            if (k == noffs) {
                if (noffs == MAX_IDS)
                    return false;
                offs[noffs++] = (IdOffset){g.rid, 0};
            }
            bool constant = u & 1, variable = u & 2;
            bool in_app = app_depth >= 0 && depth >= app_depth;
            for (uint32_t f = 0; f < g.rcount; f++) {
                uint32_t bit = offs[k].bits;
                offs[k].bits += g.rsize;
                if (constant || !variable || !in_app || g.rsize < 1 || g.rsize > 32 || bit + g.rsize > 0xFFFF)
                    continue;
                uint32_t usage = local_usage(&lc, f, g.page);
                if (usage)
                    classify(out, &g, usage, bit);
            }
        }
        /* every main item ends the local state (output and feature items change no input offsets) */
        memset(&lc, 0, sizeof(lc));
    }
    return out->usage != 0 && (out->axes || out->has_hat || out->dpad || out->button_mask);
}

void hid_gamepad_reset(HidGamepadState *st)
{
    memset(st, 0, sizeof(*st));
    st->hat = HGP_HAT_CENTER;
}

static bool read_field(const uint8_t *data, size_t n, const HidField *f, int32_t *v)
{
    if ((size_t)f->bit + f->size > n * 8)
        return false;
    size_t byte = f->bit / 8;
    int shift = f->bit % 8;
    uint64_t w = 0;
    for (size_t k = 0; k < 5 && byte + k < n; k++)
        w |= (uint64_t)data[byte + k] << (8 * k);
    uint32_t mask = f->size == 32 ? 0xFFFFFFFFu : (1u << f->size) - 1;
    uint32_t raw = (uint32_t)(w >> shift) & mask;
    if (f->min < 0 && f->size < 32 && (raw & (1u << (f->size - 1))))
        raw |= ~mask;   /* sign-extend */
    *v = f->min < 0 ? (int32_t)raw : (int32_t)(raw > 0x7FFFFFFFu ? 0x7FFFFFFF : raw);
    return true;
}

static int16_t scale_axis(const HidField *f, int32_t v)
{
    if (f->max <= f->min)
        return 0;
    if (v < f->min)
        v = f->min;
    if (v > f->max)
        v = f->max;
    return (int16_t)((int64_t)(v - f->min) * 65535 / ((int64_t)f->max - f->min) - 32768);
}

static int8_t dpad_hat(bool up, bool down, bool right, bool left)
{
    if (up && down)
        up = down = false;
    if (left && right)
        left = right = false;
    if (up)
        return right ? 1 : left ? 7 : 0;
    if (down)
        return right ? 3 : left ? 5 : 4;
    return right ? 2 : left ? 6 : HGP_HAT_CENTER;
}

bool hid_gamepad_decode(const HidGamepadLayout *l, const uint8_t *report, size_t len, HidGamepadState *st)
{
    uint8_t id = 0;
    if (l->uses_ids) {
        if (!len)
            return false;
        id = report[0];
        report++;
        len--;
    }
    bool any = false;
    int32_t v;
    for (int a = 0; a < HGP_AXES; a++)
        if ((l->axes & (1u << a)) && l->axis[a].report_id == id && read_field(report, len, &l->axis[a], &v)) {
            st->axis[a] = scale_axis(&l->axis[a], v);
            any = true;
        }
    int8_t hat = HGP_HAT_CENTER;
    bool hat_seen = false;
    if (l->has_hat && l->hat.report_id == id && read_field(report, len, &l->hat, &v)) {
        hat_seen = true;
        int64_t span = (int64_t)l->hat.max - l->hat.min + 1;
        if (span > 0 && v >= l->hat.min && v <= l->hat.max)
            hat = (int8_t)(((int64_t)v - l->hat.min) * 8 / span);
    }
    if (l->dpad) {
        bool d[4] = {false, false, false, false}, seen = false;
        for (int k = 0; k < 4; k++)
            if ((l->dpad & (1u << k)) && l->dpad_field[k].report_id == id &&
                read_field(report, len, &l->dpad_field[k], &v)) {
                d[k] = v != 0;
                seen = true;
            }
        if (seen) {
            int8_t dh = dpad_hat(d[0], d[1], d[2], d[3]);
            if (hat == HGP_HAT_CENTER)
                hat = dh;
            hat_seen = true;
        }
    }
    if (hat_seen) {
        st->hat = hat;
        any = true;
    }
    for (int bn = 0; bn < HGP_MAX_BUTTONS; bn++)
        if ((l->button_mask & (1u << bn)) && l->button[bn].report_id == id &&
            read_field(report, len, &l->button[bn], &v)) {
            if (v)
                st->buttons |= 1u << bn;
            else
                st->buttons &= ~(1u << bn);
            any = true;
        }
    return any;
}

void hid_gamepad_describe(const HidGamepadLayout *l, char *buf, size_t n)
{
    static const char *const names[HGP_AXES] = {"X", "Y", "Z", "Rx", "Ry", "Rz", "Slider", "Dial"};
    size_t p = 0;
    if (n)
        buf[0] = 0;
    for (int a = 0; a < HGP_AXES && p < n; a++)
        if (l->axes & (1u << a))
            p += (size_t)snprintf(buf + p, n - p, "%s%s", p ? " " : "", names[a]);
    if (p < n && (l->has_hat || l->dpad))
        p += (size_t)snprintf(buf + p, n - p, "%s%s", p ? ", " : "", l->has_hat ? "hat" : "D-pad");
    int nb = 0;
    for (int bn = 0; bn < HGP_MAX_BUTTONS; bn++)
        nb += (l->button_mask >> bn) & 1;
    if (p < n)
        snprintf(buf + p, n - p, "%s%d button%s", p ? ", " : "", nb, nb == 1 ? "" : "s");
}
