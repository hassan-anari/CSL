/*
 * LangSwitch: platform-independent logic (see include/ls_logic.h).
 */
#include "ls_logic.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* ---- labels ---- */

static void ls__upper(char *dst, const char *src, size_t cap) {
    size_t i = 0;
    for (; src[i] && i + 1 < cap; i++) {
        char c = src[i];
        dst[i] = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
    }
    dst[i] = 0;
}

static bool ls__same_lang(const ls_layout_info *a, const ls_layout_info *b) {
    return strcmp(a->lang, b->lang) == 0;
}

void ls_make_labels(const ls_layout_info *in, int count, char labels[][LS_LABEL_MAX]) {
    if (count > LS_MAX_LAYOUTS) count = LS_MAX_LAYOUTS;
    for (int i = 0; i < count; i++) {
        char lang[8], region[8];
        ls__upper(lang, in[i].lang[0] ? in[i].lang : "??", sizeof lang);
        ls__upper(region, in[i].region, sizeof region);

        int same_lang = 0, same_region = 0, ordinal = 0;
        for (int j = 0; j < count; j++) {
            if (!ls__same_lang(&in[i], &in[j])) continue;
            same_lang++;
            if (strcmp(in[i].region, in[j].region) == 0) {
                same_region++;
                if (j < i) ordinal++;
            }
        }
        char *out = labels[i];
        if (same_lang == 1) {
            snprintf(out, LS_LABEL_MAX, "%s", lang);
        } else if (same_region == 1 && region[0]) {
            snprintf(out, LS_LABEL_MAX, "%s-%s", lang, region);
        } else if (same_region == 1) {
            snprintf(out, LS_LABEL_MAX, "%s%d", lang, ordinal + 1);
        } else if (region[0] && same_region < same_lang) {
            snprintf(out, LS_LABEL_MAX, "%s-%s%d", lang, region, ordinal + 1);
        } else {
            snprintf(out, LS_LABEL_MAX, "%s%d", lang, ordinal + 1);
        }
    }
    /* Last guard: if two labels still collide (truncation, odd input), number them. */
    for (int i = 0; i < count; i++)
        for (int j = i + 1; j < count; j++)
            if (strcmp(labels[i], labels[j]) == 0) {
                char base[LS_LABEL_MAX];
                snprintf(base, sizeof base, "%.6s", labels[j]);
                snprintf(labels[j], LS_LABEL_MAX, "%s#%d", base, j + 1);
            }
}

/* ---- geometry ---- */

void ls_compute_geometry_ex(int count, const float *label_widths, float k, bool with_action, ls_geometry *out) {
    memset(out, 0, sizeof *out);
    if (k <= 0.0f) k = 1.0f;
    if (count < 0) count = 0;
    if (count > LS_MAX_LAYOUTS) count = LS_MAX_LAYOUTS;
    const float pad = LS_PADDING_DIP * k, gap = LS_GAP_DIP * k, h = LS_HEIGHT_DIP * k, act = LS_ACTION_DIP * k;
    float seg = LS_SEGMENT_MIN_DIP * k;
    for (int i = 0; i < count; i++) {
        float need = ceilf(label_widths ? label_widths[i] : 0.0f) + 2.0f * LS_SEGMENT_TEXT_PAD * k;
        if (need > seg) seg = need;
    }
    out->count = count;
    out->segment_width = seg;
    out->height = h;
    out->radius = LS_OUTER_RADIUS_DIP * k;
    out->inner_radius = LS_INNER_RADIUS_DIP * k;
    float x = pad;
    for (int i = 0; i < count; i++) {
        out->segments[i] = (ls_rectf){ x, pad, seg, h - 2.0f * pad };
        x += seg + gap;
    }
    if (with_action) {
        out->has_action = true;
        out->action = (ls_rectf){ x, (h - act) * 0.5f, act, act };
        x += act + gap;
    }
    out->width = (count == 0 && !with_action) ? h * 2.0f : x - gap + pad;
}

void ls_compute_geometry(int count, const float *label_widths, ls_geometry *out) {
    ls_compute_geometry_ex(count, label_widths, 1.0f, false, out);
}

void ls_compute_collapsed_ex(float active_label_width, float k, ls_collapsed *out) {
    memset(out, 0, sizeof *out);
    if (k <= 0.0f) k = 1.0f;
    float need = ceilf(active_label_width > 0 ? active_label_width : 0.0f) +
                 2.0f * (LS_COLLAPSED_INSET_DIP + LS_COLLAPSED_TEXT_PAD) * k;
    float w = LS_COLLAPSED_WIDTH_DIP * k;
    out->width = need > w ? need : w;
    out->height = LS_COLLAPSED_HEIGHT_DIP * k;
    out->radius = LS_COLLAPSED_RADIUS_DIP * k;
    float in = LS_COLLAPSED_INSET_DIP * k;
    out->pill = (ls_rectf){ in, in, out->width - 2.0f * in, out->height - 2.0f * in };
}

void ls_compute_collapsed(float active_label_width, ls_collapsed *out) { ls_compute_collapsed_ex(active_label_width, 1.0f, out); }

bool ls_in_island_shape(ls_rectf is, float radius, float x, float y) {
    if (x < is.x || x >= is.x + is.w || y < is.y || y >= is.y + is.h) return false;
    if (radius > is.h) radius = is.h;
    if (radius * 2.0f > is.w) radius = is.w * 0.5f;
    float cy = is.y + is.h - radius;
    if (y <= cy) return true;
    float cx = x < is.x + radius ? is.x + radius : (x > is.x + is.w - radius ? is.x + is.w - radius : x);
    float dx = x - cx, dy = y - cy;
    return dx * dx + dy * dy <= radius * radius;
}

/* ---- font metrics (minimal sfnt table lookup) ---- */

static uint32_t ls__be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static int ls__be16s(const uint8_t *p) { return (int16_t)((uint16_t)(p[0] << 8 | p[1])); }

static const uint8_t *ls__table(const uint8_t *d, size_t n, const char *tag, uint32_t *len) {
    if (n < 12) return NULL;
    unsigned count = (unsigned)(d[4] << 8 | d[5]);
    for (unsigned i = 0; i < count; i++) {
        size_t rec = 12 + (size_t)i * 16;
        if (rec + 16 > n) return NULL;
        if (memcmp(d + rec, tag, 4) == 0) {
            uint32_t off = ls__be32(d + rec + 8), l = ls__be32(d + rec + 12);
            if ((size_t)off + l > n) return NULL;
            *len = l;
            return d + off;
        }
    }
    return NULL;
}

static int ls__upem(const uint8_t *d, size_t n) {
    uint32_t l = 0;
    const uint8_t *head = ls__table(d, n, "head", &l);
    if (!head || l < 20) return 0;
    return (int)(head[18] << 8 | head[19]);
}

float ls_font_cap_ratio(const void *data, size_t n) {
    const uint8_t *d = data;
    uint32_t l = 0;
    int upem = d ? ls__upem(d, n) : 0;
    const uint8_t *os2 = upem ? ls__table(d, n, "OS/2", &l) : NULL;
    if (!os2 || l < 90 || ls__be16s(os2) < 2) return 0.0f;     /* sCapHeight: version 2+, offset 88 */
    return (float)ls__be16s(os2 + 88) / (float)upem;
}

float ls_font_ascent_ratio(const void *data, size_t n) {
    const uint8_t *d = data;
    uint32_t l = 0;
    int upem = d ? ls__upem(d, n) : 0;
    const uint8_t *hhea = upem ? ls__table(d, n, "hhea", &l) : NULL;
    if (!hhea || l < 8) return 0.0f;
    return (float)ls__be16s(hhea + 4) / (float)upem;
}

/* ---- island interaction state machine ---- */

void ls_interaction_defaults(ls_interaction_config *c) {
    c->method = LS_ACTIVATE_DELAYED;
    c->hover_delay = LS_HOVER_DELAY;
    c->collapse_delay = LS_COLLAPSE_DELAY;
    c->click_through = true;
    c->drag_protection = true;
}

void ls_island_init(ls_island *s) {
    memset(s, 0, sizeof *s);
    s->state = LS_ISLAND_IDLE;
    s->leave_time = -1.0;
    s->dwell_start = -1.0;
    s->right_press = -1;
    s->left_press = -1;
}

const char *ls_island_state_name(ls_island_state st) {
    switch (st) {
    case LS_ISLAND_HIDDEN: return "HIDDEN";
    case LS_ISLAND_IDLE: return "IDLE";
    case LS_ISLAND_HOVER_PENDING: return "HOVER_PENDING";
    case LS_ISLAND_EXPANDING: return "EXPANDING";
    case LS_ISLAND_INTERACTIVE: return "INTERACTIVE";
    case LS_ISLAND_COLLAPSE_PENDING: return "COLLAPSE_PENDING";
    case LS_ISLAND_COLLAPSING: return "COLLAPSING";
    case LS_ISLAND_SUGGESTION: return "SUGGESTION";
    case LS_ISLAND_FEEDBACK: return "FEEDBACK";
    }
    return "?";
}

static void ls__close(ls_island *s) {
    s->open = s->by_shortcut = s->pointed = false;
    s->leave_time = -1.0;
    s->dwell_start = -1.0;
}

static void ls__open(ls_island *s, double now, bool by_shortcut, bool pointed) {
    s->open = true;
    s->by_shortcut = by_shortcut;
    s->pointed = pointed;
    s->opened_at = now;
    s->leave_time = -1.0;
    s->dwell_start = -1.0;
}

ls_island_output ls_island_step(ls_island *s, const ls_island_input *in) {
    ls_island_output out = { LS_ISLAND_IDLE, 0.0f, false, -1.0f };
    const float done = 0.995f, closed = 0.005f;
    const ls_interaction_config *cfg = &in->cfg;
    bool press_edge = in->buttons && !s->buttons_prev;
    s->buttons_prev = in->buttons;

    if (!in->visible) {
        ls__close(s);
        s->blocked = s->gesture = false;
        s->interactive = false;
        s->state = out.state = LS_ISLAND_HIDDEN;
        return out;
    }
    /* A press that starts inside the island while it takes input is CSL's own
     * gesture: the island stays as it is until the button is released. */
    if (press_edge && s->interactive && in->pointer_in_island) s->gesture = true;
    if (!in->buttons) s->gesture = false;

    bool want_interactive;
    if (in->suggestion || in->feedback) {
        /* the correction surfaces replace the switcher while shown; leaving
         * does not close them, and the switcher starts idle afterwards */
        ls__close(s);
        out.target = 1.0f;
        out.state = in->suggestion ? LS_ISLAND_SUGGESTION : LS_ISLAND_FEEDBACK;
        want_interactive = in->suggestion;          /* feedback is click-through */
    } else {
        bool pending_collapse = false, hover_pending = false;
        if (s->open) {
            if (in->pointer_in_island) s->pointed = true;
            if (in->open_request) {
                ls__close(s);                                     /* the shortcut toggles */
            } else if (in->pointer_in_island || s->gesture) {
                s->leave_time = -1.0;
            } else if (s->by_shortcut && !s->pointed) {
                double left = LS_SHORTCUT_GRACE - (in->now - s->opened_at);
                if (left > 0) out.wake_after = (float)left;
                else ls__close(s);
            } else {
                if (s->leave_time < 0) s->leave_time = in->now;
                double gone = in->now - s->leave_time;
                if (gone < cfg->collapse_delay) {
                    out.wake_after = (float)(cfg->collapse_delay - gone);
                    pending_collapse = true;
                } else {
                    ls__close(s);
                }
            }
            if (!s->open) s->blocked = in->pointer_in_idle;       /* closed under the pointer: needs a fresh visit */
        } else if (in->open_request) {
            ls__open(s, in->now, true, in->pointer_in_island);
            s->blocked = false;
        } else if (!in->pointer_in_idle) {
            s->dwell_start = -1.0;                                /* dwell never accumulates across visits */
            s->blocked = false;
        } else if (in->buttons) {
            /* never activate under a held button; with drag protection the
             * whole visit is spent, otherwise a fresh interval starts on release */
            s->dwell_start = -1.0;
            if (cfg->drag_protection) s->blocked = true;
        } else if (!s->blocked) {
            switch (cfg->method) {
            case LS_ACTIVATE_INSTANT:
                ls__open(s, in->now, false, true);
                break;
            case LS_ACTIVATE_DELAYED:
                if (s->dwell_start < 0) s->dwell_start = in->now;
                if (in->now - s->dwell_start >= cfg->hover_delay) {
                    ls__open(s, in->now, false, true);
                } else {
                    hover_pending = true;
                    out.wake_after = (float)(cfg->hover_delay - (in->now - s->dwell_start));
                }
                break;
            case LS_ACTIVATE_ALT:
                if (in->alt) ls__open(s, in->now, false, true);
                break;
            case LS_ACTIVATE_SHORTCUT:
                break;
            }
        }
        out.target = s->open ? 1.0f : 0.0f;
        if (s->open) out.state = pending_collapse ? LS_ISLAND_COLLAPSE_PENDING
                                                  : (in->progress >= done ? LS_ISLAND_INTERACTIVE : LS_ISLAND_EXPANDING);
        else if (in->progress > closed) out.state = LS_ISLAND_COLLAPSING;
        else out.state = hover_pending ? LS_ISLAND_HOVER_PENDING : LS_ISLAND_IDLE;
        /* input belongs to CSL only while open (and not on its way out);
         * click-through off: the idle island takes its own clicks too */
        want_interactive = (s->open && !pending_collapse) || !cfg->click_through;
    }
    /* hit-test ownership never changes in the middle of a press or drag */
    if (!in->buttons) s->interactive = want_interactive;
    out.interactive = s->interactive;
    s->state = out.state;
    return out;
}

int ls_hit_segment(const ls_geometry *g, float x, float y) {
    if (!g || g->count <= 0) return -1;
    if (x < 0 || y < 0 || x >= g->width || y >= g->height) return -1;
    if (g->has_action && x >= g->action.x - LS_GAP_DIP) return -1;      /* the settings button's area */
    float gap = g->count > 1 ? g->segments[1].x - g->segments[0].x - g->segment_width : LS_GAP_DIP;
    float step = g->segment_width + gap;
    int i = (int)floorf((x - g->segments[0].x + gap * 0.5f) / step);
    if (i < 0) i = 0;
    if (i >= g->count) i = g->count - 1;
    return i;
}

/* ---- placement ---- */

int ls_dip_to_px(float dip, float scale) {
    return (int)(dip * scale + 0.5f);
}

void ls_place_ex(ls_recti work, int width_px, float scale, ls_position pos, int *x, int *y) {
    int work_w = work.right - work.left;
    int m = ls_dip_to_px(LS_SIDE_MARGIN_DIP, scale);
    int px;
    if (width_px + (pos == LS_POS_TOP_CENTER ? 0 : m) > work_w) px = work.left;
    else if (pos == LS_POS_TOP_LEFT) px = work.left + m;
    else if (pos == LS_POS_TOP_RIGHT) px = work.right - m - width_px;
    else px = work.left + (work_w - width_px) / 2;
    *x = px;
    *y = work.top + ls_dip_to_px(LS_TOP_MARGIN_DIP, scale);
}

void ls_place(ls_recti work, int width_px, float scale, int *x, int *y) {
    int work_w = work.right - work.left;
    int px = work.left + (work_w - width_px) / 2;
    if (width_px > work_w) px = work.left;
    *x = px;
    *y = work.top + ls_dip_to_px(LS_TOP_MARGIN_DIP, scale);
}

/* ---- color ---- */

static float ls__lin(uint8_t c) {
    float s = (float)c / 255.0f;
    return s <= 0.04045f ? s / 12.92f : powf((s + 0.055f) / 1.055f, 2.4f);
}

float ls_luminance(ls_rgb c) {
    return 0.2126f * ls__lin(c.r) + 0.7152f * ls__lin(c.g) + 0.0722f * ls__lin(c.b);
}

float ls_contrast(ls_rgb a, ls_rgb b) {
    float la = ls_luminance(a), lb = ls_luminance(b);
    if (la < lb) { float t = la; la = lb; lb = t; }
    return (la + 0.05f) / (lb + 0.05f);
}

ls_rgb ls_text_on(ls_rgb background) {
    ls_rgb black = { 0, 0, 0 }, white = { 255, 255, 255 };
    return ls_contrast(background, black) >= ls_contrast(background, white) ? black : white;
}

/* ---- startup command ---- */

bool ls_startup_command(const wchar_t *exe_path, wchar_t *out, size_t out_count) {
    if (!exe_path || !out || out_count == 0) return false;
    size_t n = wcslen(exe_path);
    if (n == 0 || wcschr(exe_path, L'"')) return false;
    if (n + 3 > out_count) return false;
    out[0] = L'"';
    memcpy(out + 1, exe_path, n * sizeof(wchar_t));
    out[n + 1] = L'"';
    out[n + 2] = 0;
    return true;
}
