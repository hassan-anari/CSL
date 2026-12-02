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

#include <string.h>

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
    ls_rectf cpill = ls__collapsed_pill(p);
    int n = p->geo.count;
    bool known = p->view.active >= 0 && p->view.active < n;

    /* Hovered inactive segment: a faint wash, only while open. */
    if (p->hovered >= 0 && p->hovered < n && p->hovered != p->view.active && !pal->high_contrast) {
        ls_rectf s = ls__lerp_rect(cpill, ls__seg(p, p->hovered, -1.0f), t);
        float r = ls__lerp(cpill.h * 0.5f, LS_INNER_RADIUS_DIP, t);
        cui_draw_rect(ui, (cui_rect){ ox + s.x, oy + s.y, s.w, s.h }, CUI_CORNERS(r), ls__c(pal->text, 0.10f * t));
    }

    /* Accent pill: the collapsed pill grows into the active segment and slides between segments. */
    if (p->pill_alpha > 0.0f && n > 0) {
        ls_rectf r = ls__lerp_rect(cpill, ls__seg(p, 0, p->pill_x), t);
        float rad = ls__lerp(cpill.h * 0.5f, LS_INNER_RADIUS_DIP, t);
        cui_draw_rect(ui, (cui_rect){ ox + r.x, oy + r.y, r.w, r.h }, CUI_CORNERS(rad), ls__c(pal->accent, p->pill_alpha));
    }

    /* Labels: each starts on the collapsed pill and moves to its segment.
     * Inactive labels fade in as the island opens, so collapsed shows one. */
    for (int i = 0; i < n; i++) {
        const char *s = p->view.labels[i] ? p->view.labels[i] : "";
        bool active = i == p->view.active;
        float a = active ? 1.0f : (pal->high_contrast ? (t > 0.5f ? 1.0f : 0.0f) : t * t * 0.9f);
        if (a <= 0.0f) continue;
        ls_rectf r = ls__lerp_rect(cpill, ls__seg(p, i, -1.0f), t);
        ls__text_centered(ui, p, r, ox, oy, s, active ? ls__c(pal->accent_text, 1.0f) : ls__c(pal->text, a));
    }
    if (!known) ls__text_centered(ui, p, cpill, ox, oy, "--", ls__c(pal->text, 1.0f - t));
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

    /* The pointer is tested against the island as drawn last frame, which is
     * also the native window region the pointer was delivered through. */
    cui_id expand_id = cui_make_id(ui, "ls.expand");
    float t_prev = ls__clamp01(island->progress);
    ls_rectf cur = {
        (cw - ls__lerp(p->col.width, p->geo.width, t_prev)) * 0.5f, 0.0f,
        ls__lerp(p->col.width, p->geo.width, t_prev), ls__lerp(p->col.height, p->geo.height, t_prev)
    };
    float cur_r = ls__lerp(p->col.radius, LS_OUTER_RADIUS_DIP, t_prev);
    ls_island_input in;
    memset(&in, 0, sizeof in);
    in.now = cui_time(ui);
    in.visible = visible;
    in.pointer_inside = c.hovered && ls__in_island(cur, cur_r, mx, my);
    in.progress = t_prev;

    ls_island_output o = ls_island_step(island, &in);
    /* Retarget; the spring keeps its position and velocity, so a re-entry
     * during collapse reverses smoothly. */
    float t = ls__clamp01(cui_animate_spring(ui, expand_id, o.target, LS_EXPAND_DURATION, 0.0f));
    island->progress = t;
    if (o.wake_after >= 0.0f) cui_request_wakeup(ui, o.wake_after);

    p->t = t;
    p->island.w = ls__lerp(p->col.width, p->geo.width, t);
    p->island.h = ls__lerp(p->col.height, p->geo.height, t);
    p->island.x = (cw - p->island.w) * 0.5f;
    p->island.y = 0.0f;
    p->radius = ls__lerp(p->col.radius, LS_OUTER_RADIUS_DIP, t);

    bool known = view->active >= 0 && view->active < p->geo.count;
    float target_x = known ? p->geo.segments[view->active].x : (p->geo.count ? p->geo.segments[0].x : 0.0f);
    p->pill_x = cui_animate_spring(ui, cui_make_id(ui, "ls.pill"), target_x, LS_SWITCH_DURATION, 0.0f);
    p->pill_alpha = ls__clamp01(cui_animate_spring(ui, cui_make_id(ui, "ls.pill.alpha"), known ? 1.0f : 0.0f, LS_SWITCH_DURATION, 0.0f));

    /* Segments take clicks only once the island is mostly open. */
    int hit = -1;
    if (in.pointer_inside && t > 0.6f) {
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
