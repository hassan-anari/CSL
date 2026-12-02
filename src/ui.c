/*
 * LangSwitch: the Dynamic Island, drawn and hit tested with CUI
 * (see include/ls_ui.h).
 *
 * One CUI canvas covers the native window. The island is drawn inside it,
 * centered and hanging from the top edge. One CUI spring drives the
 * expansion (width from the center, height from the top), one the accent
 * pill. The state machine (ls_island_step) decides the target; reversing
 * mid-animation only changes the spring's target. Frames are requested only
 * while a spring moves or the collapse delay runs; reduced motion snaps.
 */
#include "ls_ui.h"

#include <stdio.h>
#include <string.h>

/* ---- correction surface ---- */

#define LS__N_HEAD 12.0f
#define LS__N_ORIG 13.0f
#define LS__N_CORR 15.0f
#define LS__N_BTN  13.0f
#define LS__N_BTN_H 28.0f

typedef struct ls__nlayout {
    float w, h;
    int lines;                        /* corrected text lines */
    int line_start[LS_NOTICE_LINES], line_len[LS_NOTICE_LINES];
    bool ellipsis;                    /* last line ends with "…" */
    float y_head, y_orig, y_corr, line_h, y_btn;
    ls_rectf apply, dismiss;
    bool result;
} ls__nlayout;

static float ls__w(cui_ctx *ui, cui_font f, float size, const char *s, int n) {
    return n > 0 ? cui_measure_text(ui, f, size, s, n).width : 0.0f;
}

/* Greedy wrapping at spaces with shaped widths. */
static int ls__wrap(cui_ctx *ui, cui_font f, float size, const char *s, int n, float maxw,
                    int *starts, int *lens, int max_lines, bool *ellipsis) {
    int lines = 0, i = 0;
    *ellipsis = false;
    while (i < n && lines < max_lines) {
        while (i < n && s[i] == ' ') i++;
        int best = -1, j = i;
        while (j <= n) {
            if (j == n || s[j] == ' ' || s[j] == '\n') {
                if (ls__w(ui, f, size, s + i, j - i) <= maxw || best < 0) best = j;
                else break;
                if (j == n || s[j] == '\n') break;
            }
            j++;
        }
        if (best < 0) best = n;
        /* an overlong word: cut at the width, on a UTF-8 boundary */
        while (best > i + 1 && ls__w(ui, f, size, s + i, best - i) > maxw) {
            best--;
            while (best > i && ((unsigned char)s[best] & 0xC0) == 0x80) best--;
        }
        starts[lines] = i; lens[lines] = best - i; lines++;
        i = best;
        if (i < n && s[i] == '\n') i++;
    }
    while (i < n && s[i] == ' ') i++;
    if (i < n) *ellipsis = true;
    return lines;
}

static bool ls__rtl(const char *s, int n) {
    for (int i = 0; i < n;) {
        uint32_t cp = 0;
        unsigned char c = (unsigned char)s[i];
        int k = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : 4;
        if (k == 2 && i + 1 < n) cp = ((uint32_t)(c & 0x1F) << 6) | ((unsigned char)s[i + 1] & 0x3F);
        else if (k == 1) cp = c;
        if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z')) return false;
        if (cp >= 0x0590 && cp <= 0x08FF) return true;
        i += k;
    }
    return false;
}

static void ls__notice_layout(cui_ctx *ui, const ls_view *v, ls__nlayout *L) {
    memset(L, 0, sizeof *L);
    const ls_notice *nt = &v->notice;
    cui_font f = v->font;
    const float pad = LS_NOTICE_PAD_DIP;
    if (nt->kind == LS_NOTICE_RESULT) {
        const char *m = nt->message ? nt->message : "";
        L->result = true;
        L->w = ls__w(ui, f, LS__N_ORIG, m, (int)strlen(m)) + 2 * 18.0f + 14.0f;
        if (L->w < 120.0f) L->w = 120.0f;
        if (L->w > LS_NOTICE_MAX_WIDTH_DIP) L->w = LS_NOTICE_MAX_WIDTH_DIP;
        L->h = 34.0f;
        return;
    }
    const char *orig = nt->original ? nt->original : "", *corr = nt->corrected ? nt->corrected : "";
    float want = ls__w(ui, f, LS__N_CORR, corr, (int)strlen(corr)) + 2 * pad;
    float ow = ls__w(ui, f, LS__N_ORIG, orig, (int)strlen(orig)) + 2 * pad;
    if (ow > want) want = ow;
    L->w = want < LS_NOTICE_MIN_WIDTH_DIP ? LS_NOTICE_MIN_WIDTH_DIP : want > LS_NOTICE_MAX_WIDTH_DIP ? LS_NOTICE_MAX_WIDTH_DIP : want;
    L->lines = ls__wrap(ui, f, LS__N_CORR, corr, (int)strlen(corr), L->w - 2 * pad, L->line_start, L->line_len,
                        LS_NOTICE_LINES, &L->ellipsis);
    if (nt->cut) L->ellipsis = true;
    if (L->lines == 0) L->lines = 1;
    L->line_h = 21.0f;
    L->y_head = 8.0f;
    L->y_orig = L->y_head + 20.0f;
    L->y_corr = L->y_orig + 21.0f;
    L->y_btn = L->y_corr + L->line_h * (float)L->lines + 8.0f;
    L->h = L->y_btn + LS__N_BTN_H + 10.0f;
    float bw_apply = ls__w(ui, f, LS__N_BTN, "Apply", 5) + 28.0f, bw_dis = ls__w(ui, f, LS__N_BTN, "Dismiss", 7) + 24.0f;
    L->apply = (ls_rectf){ L->w - pad - bw_apply, L->y_btn, bw_apply, LS__N_BTN_H };
    L->dismiss = (ls_rectf){ L->apply.x - 6.0f - bw_dis, L->y_btn, bw_dis, LS__N_BTN_H };
}


typedef struct ls__paint {
    ls_view view;
    ls_geometry geo;          /* expanded, relative to the expanded island */
    ls_collapsed col;         /* collapsed, relative to the collapsed island */
    float canvas_w;
    float t;                  /* expansion 0..1 */
    float pill_x;             /* animated pill position in expanded geometry */
    float pill_alpha;
    int hovered;
    ls_rectf island;
    float radius;
    float n;                  /* correction surface 0..1 */
    ls__nlayout nl;
    int hover_btn;            /* 1 apply, 2 dismiss */
} ls__paint;

static cui_color ls__c(ls_rgb c, float alpha) {
    if (alpha < 0) alpha = 0;
    if (alpha > 1) alpha = 1;
    cui_color out = { c.r, c.g, c.b, (uint8_t)(alpha * 255.0f + 0.5f) };
    if (out.a == 0) out.r = out.g = out.b = 0;
    return out;
}

static float ls__lerp(float a, float b, float t) { return a + (b - a) * t; }
static float ls__clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
static ls_rectf ls__lerp_rect(ls_rectf a, ls_rectf b, float t) {
    ls_rectf r = { ls__lerp(a.x, b.x, t), ls__lerp(a.y, b.y, t), ls__lerp(a.w, b.w, t), ls__lerp(a.h, b.h, t) };
    return r;
}

void ls_ui_apply_settings(cui_ctx *ui, const ls_palette *palette) {
    cui_theme *t = cui_theme_get(ui);
    t->colors[CUI_TOKEN_BACKGROUND] = CUI_TRANSPARENT;
    cui_set_reduced_motion(ui, palette->reduced_motion);
}

static float ls__label_width(cui_ctx *ui, const ls_view *view, int i) {
    const char *s = (i >= 0 && i < view->count && view->labels[i]) ? view->labels[i] : "--";
    return cui_measure_text(ui, view->font, LS_FONT_SIZE_DIP, s, (int)strlen(s)).width;
}

void ls_ui_measure(cui_ctx *ui, const ls_view *view, ls_geometry *out) {
    float widths[LS_MAX_LAYOUTS];
    int n = view->count > LS_MAX_LAYOUTS ? LS_MAX_LAYOUTS : view->count;
    for (int i = 0; i < n; i++) widths[i] = ls__label_width(ui, view, i);
    ls_compute_geometry(n, widths, out);
}


void ls_ui_canvas_size(cui_ctx *ui, const ls_view *view, float *w, float *h) {
    ls_geometry geo;
    ls_collapsed col;
    ls_ui_measure(ui, view, &geo);
    float widest = 0.0f;   /* any label may become the active one */
    for (int i = 0; i < view->count && i < LS_MAX_LAYOUTS; i++) {
        float lw = ls__label_width(ui, view, i);
        if (lw > widest) widest = lw;
    }
    if (view->count == 0) widest = ls__label_width(ui, view, -1);
    ls_compute_collapsed(widest, &col);
    *w = geo.width > col.width ? geo.width : col.width;
    *h = geo.height > col.height ? geo.height : col.height;
    if (view->notice.kind != LS_NOTICE_NONE) {
        ls__nlayout L;
        ls__notice_layout(ui, view, &L);
        if (L.w > *w) *w = L.w;
        if (L.h > *h) *h = L.h;
    }
}

/* Expanded segment i, in canvas coordinates. */
static ls_rectf ls__seg(const ls__paint *p, int i, float pill_x) {
    float ex = (p->canvas_w - p->geo.width) * 0.5f;
    ls_rectf s = p->geo.segments[i];
    if (pill_x >= 0) s.x = pill_x;
    s.x += ex;
    return s;
}

static ls_rectf ls__collapsed_pill(const ls__paint *p) {
    ls_rectf r = p->col.pill;
    r.x += (p->canvas_w - p->col.width) * 0.5f;
    return r;
}

static void ls__text_centered(cui_ctx *ui, const ls__paint *p, ls_rectf r, float ox, float oy, const char *s, cui_color c) {
    int len = (int)strlen(s);
    cui_text_metrics m = cui_measure_text(ui, p->view.font, LS_FONT_SIZE_DIP, s, len);
    float tx = ox + r.x + (r.w - m.width) * 0.5f;
    float ty = oy + r.y + (r.h - m.line_height) * 0.5f;
    cui_draw_text(ui, p->view.font, LS_FONT_SIZE_DIP, (cui_vec2){ tx, ty }, c, s, len);
}

static void ls__line(cui_ctx *ui, cui_font f, float size, float x, float y, float w, const char *s, int n, cui_color c, bool ellipsis) {
    char buf[700];
    if (n > (int)sizeof buf - 4) n = (int)sizeof buf - 4;
    memcpy(buf, s, (size_t)n);
    if (ellipsis) { memcpy(buf + n, "\xE2\x80\xA6", 3); n += 3; }
    float tw = ls__w(ui, f, size, buf, n);
    float tx = ls__rtl(buf, n) ? x + w - tw : x;
    cui_draw_text(ui, f, size, (cui_vec2){ tx, y }, c, buf, n);
}

static void ls__paint_notice(cui_ctx *ui, const ls__paint *p, float ox, float oy) {
    const ls_palette *pal = &p->view.palette;
    const ls_notice *nt = &p->view.notice;
    const ls__nlayout *L = &p->nl;
    float a = p->n <= 0.9f ? 0.0f : (p->n - 0.9f) * 10.0f;    /* content once the shape is (nearly) there */
    if (a <= 0.0f || nt->kind == LS_NOTICE_NONE) return;
    cui_font f = p->view.font;
    /* anchored to the island's bottom while it finishes growing, so nothing
     * ever sits outside its rounded shape */
    float x0 = ox + (p->canvas_w - L->w) * 0.5f, y0 = oy + (p->island.h - L->h);
    const float pad = LS_NOTICE_PAD_DIP;
    if (L->result) {
        const char *m = nt->message ? nt->message : "";
        cui_draw_rect(ui, (cui_rect){ x0 + 16.0f, y0 + 13.0f, 8.0f, 8.0f }, CUI_CORNERS(4.0f),
                      ls__c(nt->success ? pal->accent : pal->text, a * (nt->success ? 1.0f : 0.6f)));
        cui_text_metrics mm = cui_measure_text(ui, f, LS__N_ORIG, m, (int)strlen(m));
        cui_draw_text(ui, f, LS__N_ORIG, (cui_vec2){ x0 + 32.0f, y0 + (L->h - mm.line_height) * 0.5f }, ls__c(pal->text, a), m, (int)strlen(m));
        return;
    }
    /* header: indicator and direction */
    char head[32];
    snprintf(head, sizeof head, "%s \xE2\x86\x92 %s", nt->from_label ? nt->from_label : "", nt->to_label ? nt->to_label : "");
    cui_draw_rect(ui, (cui_rect){ x0 + pad, y0 + L->y_head + 4.0f, 7.0f, 7.0f }, CUI_CORNERS(3.5f), ls__c(pal->accent, a));
    cui_draw_text(ui, f, LS__N_HEAD, (cui_vec2){ x0 + pad + 13.0f, y0 + L->y_head - 1.0f }, ls__c(pal->text, 0.65f * a), head, (int)strlen(head));
    /* original, dimmed, one line */
    const char *orig = nt->original ? nt->original : "";
    int os[1], ol[1];
    bool oe;
    ls__wrap(ui, f, LS__N_ORIG, orig, (int)strlen(orig), L->w - 2 * pad, os, ol, 1, &oe);
    ls__line(ui, f, LS__N_ORIG, x0 + pad, y0 + L->y_orig, L->w - 2 * pad, orig + os[0], ol[0], ls__c(pal->text, 0.55f * a), oe || nt->cut);
    /* corrected, wrapped */
    const char *corr = nt->corrected ? nt->corrected : "";
    for (int i = 0; i < L->lines; i++)
        ls__line(ui, f, LS__N_CORR, x0 + pad, y0 + L->y_corr + L->line_h * (float)i, L->w - 2 * pad, corr + L->line_start[i],
                 L->line_len[i], ls__c(pal->text, a), L->ellipsis && i == L->lines - 1);
    /* buttons */
    cui_rect ap = { x0 + L->apply.x, y0 + L->apply.y, L->apply.w, L->apply.h };
    cui_rect ds = { x0 + L->dismiss.x, y0 + L->dismiss.y, L->dismiss.w, L->dismiss.h };
    cui_draw_rect(ui, ap, CUI_CORNERS(LS__N_BTN_H * 0.5f), ls__c(pal->accent, a * (p->hover_btn == 1 ? 1.0f : 0.92f)));
    cui_draw_rect(ui, ds, CUI_CORNERS(LS__N_BTN_H * 0.5f), ls__c(pal->text, a * (p->hover_btn == 2 ? 0.16f : 0.08f)));
    ls__line(ui, f, LS__N_BTN, ap.x + 14.0f, ap.y + 5.0f, ap.w - 28.0f, "Apply", 5, ls__c(pal->accent_text, a), false);
    ls__line(ui, f, LS__N_BTN, ds.x + 12.0f, ds.y + 5.0f, ds.w - 24.0f, "Dismiss", 7, ls__c(pal->text, a), false);
}

static void ls__paint_island(cui_ctx *ui, cui_rect rect, void *user) {
    const ls__paint *p = *(ls__paint *const *)user;
    if (!p) return;
    const ls_palette *pal = &p->view.palette;
    const float t = p->t, ox = rect.x, oy = rect.y;
    const ls_rectf is = p->island;

    /* Glass surface hanging from the top edge: square top corners, rounded
     * lower corners. The outline's top edge sits above the canvas, so only
     * the sides and bottom show a hairline. */
    cui_rect body = { ox + is.x, oy + is.y - 1.0f, is.w, is.h + 1.0f };
    cui_corners corners = { 0.0f, 0.0f, p->radius, p->radius };
    cui_draw_rect_border(ui, body, corners, ls__c(pal->surface, (float)pal->surface_alpha / 255.0f),
                         ls__c(pal->border, (float)pal->border_alpha / 255.0f), 1.0f);

    cui_push_clip(ui, (cui_rect){ ox + is.x, oy + is.y, is.w, is.h });
    if (p->n > 0.0f) ls__paint_notice(ui, p, ox, oy);
    if (p->n >= 0.5f) { cui_pop_clip(ui); return; }
    const float sw = 1.0f - 2.0f * p->n;      /* switcher content fades out as the surface opens */
    ls_rectf cpill = ls__collapsed_pill(p);
    int n = p->geo.count;
    bool known = p->view.active >= 0 && p->view.active < n;

    /* Hovered inactive segment: a faint wash, only while open. */
    if (p->hovered >= 0 && p->hovered < n && p->hovered != p->view.active && !pal->high_contrast) {
        ls_rectf s = ls__lerp_rect(cpill, ls__seg(p, p->hovered, -1.0f), t);
        float r = ls__lerp(cpill.h * 0.5f, LS_INNER_RADIUS_DIP, t);
        cui_draw_rect(ui, (cui_rect){ ox + s.x, oy + s.y, s.w, s.h }, CUI_CORNERS(r), ls__c(pal->text, 0.10f * t * sw));
    }

    /* Accent pill: the collapsed pill grows into the active segment and slides between segments. */
    if (p->pill_alpha > 0.0f && n > 0) {
        ls_rectf r = ls__lerp_rect(cpill, ls__seg(p, 0, p->pill_x), t);
        float rad = ls__lerp(cpill.h * 0.5f, LS_INNER_RADIUS_DIP, t);
        cui_draw_rect(ui, (cui_rect){ ox + r.x, oy + r.y, r.w, r.h }, CUI_CORNERS(rad), ls__c(pal->accent, p->pill_alpha * sw));
    }

    /* Labels: each starts on the collapsed pill and moves to its segment.
     * Inactive labels fade in as the island opens, so collapsed shows one. */
    for (int i = 0; i < n; i++) {
        const char *s = p->view.labels[i] ? p->view.labels[i] : "";
        bool active = i == p->view.active;
        float a = active ? 1.0f : (pal->high_contrast ? (t > 0.5f ? 1.0f : 0.0f) : t * t * 0.9f);
        if (a <= 0.0f) continue;
        ls_rectf r = ls__lerp_rect(cpill, ls__seg(p, i, -1.0f), t);
        ls__text_centered(ui, p, r, ox, oy, s, active ? ls__c(pal->accent_text, sw) : ls__c(pal->text, a * sw));
    }
    if (!known) ls__text_centered(ui, p, cpill, ox, oy, "--", ls__c(pal->text, (1.0f - t) * sw));
    cui_pop_clip(ui);
}

/* Is (x, y) inside the island's rounded shape? */
static bool ls__in_island(ls_rectf is, float radius, float x, float y) {
    if (x < is.x || x >= is.x + is.w || y < is.y || y >= is.y + is.h) return false;
    float cy = is.y + is.h - radius;
    if (y <= cy) return true;
    float cx = x < is.x + radius ? is.x + radius : (x > is.x + is.w - radius ? is.x + is.w - radius : x);
    float dx = x - cx, dy = y - cy;
    return dx * dx + dy * dy <= radius * radius;
}

ls_frame_result ls_ui_frame(cui_ctx *ui, const ls_view *view, ls_island *island, bool visible) {
    ls_frame_result res;
    memset(&res, 0, sizeof res);
    res.clicked = res.right_clicked = res.hovered = -1;
    res.wake_after = -1.0f;

    /* Paint data lives in CUI's frame arena; the canvas copies only the
     * pointer and paints at cui_end_frame, after the values below are set. */
    ls__paint *p = cui_frame_alloc(ui, sizeof *p);
    ls__paint local;
    ls__paint *paint = p;
    if (!p) { memset(&local, 0, sizeof local); p = &local; }
    memset(p, 0, sizeof *p);
    p->view = *view;
    ls_ui_measure(ui, view, &p->geo);
    ls_compute_collapsed(ls__label_width(ui, view, view->active), &p->col);
    float cw, ch;
    ls_ui_canvas_size(ui, view, &cw, &ch);
    p->canvas_w = cw;

    cui_canvas_result c = cui_canvas(ui, "ls.island", CUI_PX(cw), CUI_PX(ch), ls__paint_island, &paint, sizeof paint);
    cui_vec2 m = cui_mouse_pos(ui);
    float mx = m.x - c.rect.x, my = m.y - c.rect.y;

    /* The correction surface, when there is one. */
    bool has_notice = view->notice.kind != LS_NOTICE_NONE;
    if (has_notice) {
        ls__notice_layout(ui, view, &p->nl);
        island->notice_w = p->nl.w;
        island->notice_h = p->nl.h;
    }

    /* The pointer is tested against the island as drawn last frame, which is
     * also the native window region the pointer was delivered through. */
    cui_id expand_id = cui_make_id(ui, "ls.expand");
    float t_prev = ls__clamp01(island->progress), n_prev = ls__clamp01(island->notice_progress);
    float bw = ls__lerp(p->col.width, p->geo.width, t_prev), bh = ls__lerp(p->col.height, p->geo.height, t_prev);
    float br = ls__lerp(p->col.radius, LS_OUTER_RADIUS_DIP, t_prev);
    ls_rectf cur;
    cur.w = ls__lerp(bw, island->notice_w > 0 ? island->notice_w : bw, n_prev);
    cur.h = ls__lerp(bh, island->notice_h > 0 ? island->notice_h : bh, n_prev);
    cur.x = (cw - cur.w) * 0.5f;
    cur.y = 0.0f;
    float cur_r = ls__lerp(br, LS_OUTER_RADIUS_DIP, n_prev);
    ls_island_input in;
    memset(&in, 0, sizeof in);
    in.now = cui_time(ui);
    in.visible = visible;
    in.pointer_inside = c.hovered && ls__in_island(cur, cur_r, mx, my);
    in.progress = t_prev;
    in.suggestion = view->notice.kind == LS_NOTICE_SUGGESTION;
    in.result = view->notice.kind == LS_NOTICE_RESULT;

    ls_island_output o = ls_island_step(island, &in);
    /* Retarget; the spring keeps its position and velocity, so a re-entry
     * during collapse reverses smoothly. */
    float t = ls__clamp01(cui_animate_spring(ui, expand_id, has_notice ? 0.0f : o.target, LS_EXPAND_DURATION, 0.0f));
    float n = ls__clamp01(cui_animate_spring(ui, cui_make_id(ui, "ls.notice"), has_notice ? 1.0f : 0.0f, LS_EXPAND_DURATION, 0.0f));
    island->progress = t;
    island->notice_progress = n;
    if (!has_notice && n <= 0.0f) island->notice_w = island->notice_h = 0.0f;
    if (o.wake_after >= 0.0f) cui_request_wakeup(ui, o.wake_after);

    p->t = t;
    p->n = n;
    float w0 = ls__lerp(p->col.width, p->geo.width, t), h0 = ls__lerp(p->col.height, p->geo.height, t);
    float r0 = ls__lerp(p->col.radius, LS_OUTER_RADIUS_DIP, t);
    p->island.w = ls__lerp(w0, island->notice_w > 0 ? island->notice_w : w0, n);
    p->island.h = ls__lerp(h0, island->notice_h > 0 ? island->notice_h : h0, n);
    p->island.x = (cw - p->island.w) * 0.5f;
    p->island.y = 0.0f;
    p->radius = ls__lerp(r0, LS_OUTER_RADIUS_DIP, n);
    if (p->radius > p->island.h * 0.5f) p->radius = p->island.h * 0.5f;   /* a short surface: full round ends */

    /* Suggestion buttons, once the surface is open. */
    if (has_notice && !p->nl.result && n > 0.9f && in.pointer_inside) {
        float nx = mx - (cw - p->nl.w) * 0.5f;
        ls_rectf A = p->nl.apply, D = p->nl.dismiss;
        bool on_a = nx >= A.x && nx < A.x + A.w && my >= A.y && my < A.y + A.h;
        bool on_d = nx >= D.x && nx < D.x + D.w && my >= D.y && my < D.y + D.h;
        p->hover_btn = on_a ? 1 : on_d ? 2 : 0;
        if (c.clicked) { res.apply = on_a; res.dismiss = on_d; }
    }
    res.notice_progress = n;

    bool known = view->active >= 0 && view->active < p->geo.count;
    float target_x = known ? p->geo.segments[view->active].x : (p->geo.count ? p->geo.segments[0].x : 0.0f);
    p->pill_x = cui_animate_spring(ui, cui_make_id(ui, "ls.pill"), target_x, LS_SWITCH_DURATION, 0.0f);
    p->pill_alpha = ls__clamp01(cui_animate_spring(ui, cui_make_id(ui, "ls.pill.alpha"), known ? 1.0f : 0.0f, LS_SWITCH_DURATION, 0.0f));

    /* Segments take clicks only once the island is mostly open. */
    int hit = -1;
    if (in.pointer_inside && t > 0.6f && n < 0.1f) {
        float ex = (cw - p->geo.width) * 0.5f;
        hit = ls_hit_segment(&p->geo, mx - ex, my);
    }
    p->hovered = hit;

    res.hovered = hit;
    res.pointer_inside = in.pointer_inside;
    res.clicked = (c.clicked && hit >= 0) ? hit : -1;
    /* Right click: press and release on the same segment. */
    if (cui_mouse_clicked(ui, CUI_MOUSE_RIGHT)) island->right_press = hit;
    else if (!cui_mouse_down(ui, CUI_MOUSE_RIGHT)) {
        if (island->right_press >= 0 && island->right_press == hit) res.right_clicked = hit;
        island->right_press = -1;
    }
    res.state = o.state;
    res.progress = t;
    res.island = p->island;
    res.island_radius = p->radius;
    res.wake_after = o.wake_after;
    return res;
}
