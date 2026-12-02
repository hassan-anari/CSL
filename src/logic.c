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

void ls_compute_geometry(int count, const float *label_widths, ls_geometry *out) {
    memset(out, 0, sizeof *out);
    if (count < 0) count = 0;
    if (count > LS_MAX_LAYOUTS) count = LS_MAX_LAYOUTS;
    float seg = LS_SEGMENT_MIN_DIP;
    for (int i = 0; i < count; i++) {
        float need = ceilf(label_widths ? label_widths[i] : 0.0f) + 2.0f * LS_SEGMENT_TEXT_PAD;
        if (need > seg) seg = need;
    }
    out->count = count;
    out->segment_width = seg;
    out->height = LS_HEIGHT_DIP;
    if (count == 0) {
        out->width = LS_HEIGHT_DIP * 2.0f;
        return;
    }
    out->width = 2.0f * LS_PADDING_DIP + (float)count * seg + (float)(count - 1) * LS_GAP_DIP;
    for (int i = 0; i < count; i++) {
        out->segments[i].x = LS_PADDING_DIP + (float)i * (seg + LS_GAP_DIP);
        out->segments[i].y = LS_PADDING_DIP;
        out->segments[i].w = seg;
        out->segments[i].h = LS_HEIGHT_DIP - 2.0f * LS_PADDING_DIP;
    }
}

void ls_compute_collapsed(float active_label_width, ls_collapsed *out) {
    memset(out, 0, sizeof *out);
    float need = ceilf(active_label_width > 0 ? active_label_width : 0.0f) +
                 2.0f * (LS_COLLAPSED_INSET_DIP + LS_COLLAPSED_TEXT_PAD);
    out->width = need > LS_COLLAPSED_WIDTH_DIP ? need : LS_COLLAPSED_WIDTH_DIP;
    out->height = LS_COLLAPSED_HEIGHT_DIP;
    out->radius = LS_COLLAPSED_RADIUS_DIP;
    out->pill.x = LS_COLLAPSED_INSET_DIP;
    out->pill.y = LS_COLLAPSED_INSET_DIP;
    out->pill.w = out->width - 2.0f * LS_COLLAPSED_INSET_DIP;
    out->pill.h = out->height - 2.0f * LS_COLLAPSED_INSET_DIP;
}

/* ---- island state machine ---- */

void ls_island_init(ls_island *s) {
    memset(s, 0, sizeof *s);
    s->state = LS_ISLAND_COLLAPSED;
    s->leave_time = -1.0;
    s->right_press = -1;
}

const char *ls_island_state_name(ls_island_state st) {
    switch (st) {
    case LS_ISLAND_HIDDEN: return "HIDDEN";
    case LS_ISLAND_COLLAPSED: return "COLLAPSED";
    case LS_ISLAND_EXPANDING: return "EXPANDING";
    case LS_ISLAND_EXPANDED: return "EXPANDED";
    case LS_ISLAND_COLLAPSING: return "COLLAPSING";
    case LS_ISLAND_CORRECTION_SUGGESTION: return "CORRECTION_SUGGESTION";
    case LS_ISLAND_CORRECTION_RESULT: return "CORRECTION_RESULT";
    }
    return "?";
}

ls_island_output ls_island_step(ls_island *s, const ls_island_input *in) {
    ls_island_output out = { LS_ISLAND_COLLAPSED, 0.0f, -1.0f };
    const float done = 0.995f, closed = 0.005f;
    if (!in->visible) {
        s->open = false;
        s->leave_time = -1.0;
        s->state = out.state = LS_ISLAND_HIDDEN;
        return out;
    }
    if (in->suggestion || in->result) {
        /* The correction surfaces use the open island; leaving does not close them. */
        s->open = true;
        s->leave_time = -1.0;
        out.target = 1.0f;
        s->state = out.state = in->suggestion ? LS_ISLAND_CORRECTION_SUGGESTION : LS_ISLAND_CORRECTION_RESULT;
        return out;
    }
    if (in->pointer_inside) {
        s->open = true;
        s->leave_time = -1.0;
    } else if (s->open) {
        if (s->leave_time < 0) s->leave_time = in->now;
        double gone = in->now - s->leave_time;
        if (gone < LS_COLLAPSE_DELAY) {
            out.wake_after = (float)(LS_COLLAPSE_DELAY - gone);
        } else {
            s->open = false;
            s->leave_time = -1.0;
        }
    }
    out.target = s->open ? 1.0f : 0.0f;
    if (s->open) out.state = in->progress >= done ? LS_ISLAND_EXPANDED : LS_ISLAND_EXPANDING;
    else out.state = in->progress <= closed ? LS_ISLAND_COLLAPSED : LS_ISLAND_COLLAPSING;
    s->state = out.state;
    return out;
}

int ls_hit_segment(const ls_geometry *g, float x, float y) {
    if (!g || g->count <= 0) return -1;
    if (x < 0 || y < 0 || x >= g->width || y >= g->height) return -1;
    float step = g->segment_width + LS_GAP_DIP;
    int i = (int)floorf((x - LS_PADDING_DIP + LS_GAP_DIP * 0.5f) / step);
    if (i < 0) i = 0;
    if (i >= g->count) i = g->count - 1;
    return i;
}

/* ---- placement ---- */

int ls_dip_to_px(float dip, float scale) {
    return (int)(dip * scale + 0.5f);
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
