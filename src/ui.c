/*
 * LangSwitch: the capsule, drawn and hit tested with CUI (see include/ls_ui.h).
 *
 * One CUI canvas covers the capsule. CUI reports hover, press and click for
 * it; the segment is found from the pointer position. CUI's springs drive the
 * hover fade and the sliding accent pill, so frames are only requested while
 * something moves, and reduced motion makes both snap.
 */
#include "ls_ui.h"

#include <string.h>

typedef struct ls__paint {
    ls_geometry geo;
    ls_view view;
    float visibility;   /* 0..1 hover amount */
    float pill_x;       /* animated accent pill position (DIP) */
    float pill_alpha;   /* 0 when no layout is known */
    int hovered;
} ls__paint;

static cui_color ls__c(ls_rgb c, float alpha) {
    if (alpha < 0) alpha = 0;
    if (alpha > 1) alpha = 1;
    cui_color out = { c.r, c.g, c.b, (uint8_t)(alpha * 255.0f + 0.5f) };
    if (out.a == 0) out.r = out.g = out.b = 0;
    return out;
}

void ls_ui_apply_settings(cui_ctx *ui, const ls_palette *palette) {
    cui_theme *t = cui_theme_get(ui);
    t->colors[CUI_TOKEN_BACKGROUND] = CUI_TRANSPARENT;
    cui_set_reduced_motion(ui, palette->reduced_motion);
}

void ls_ui_measure(cui_ctx *ui, const ls_view *view, ls_geometry *out) {
    float widths[LS_MAX_LAYOUTS];
    int n = view->count > LS_MAX_LAYOUTS ? LS_MAX_LAYOUTS : view->count;
    for (int i = 0; i < n; i++) {
        const char *s = view->labels[i] ? view->labels[i] : "";
        widths[i] = cui_measure_text(ui, view->font, LS_FONT_SIZE_DIP, s, (int)strlen(s)).width;
    }
    ls_compute_geometry(n, widths, out);
}

static void ls__paint_capsule(cui_ctx *ui, cui_rect rect, void *user) {
    const ls__paint *p = *(ls__paint *const *)user;
    if (!p) return;
    const ls_palette *pal = &p->view.palette;
    const float v = p->visibility;
    const float ox = rect.x, oy = rect.y;
    cui_rect outer = { ox, oy, p->geo.width, p->geo.height };

    /* Capsule: translucent fill and a hairline edge so it reads on any background. */
    float fill_a = (float)pal->surface_alpha / 255.0f;
    cui_draw_rect_border(ui, outer, CUI_CORNERS(LS_OUTER_RADIUS_DIP),
                         ls__c(pal->surface, fill_a),
                         ls__c(pal->border, (float)pal->border_alpha / 255.0f), 1.0f);

    /* Hovered inactive segment: a faint wash. */
    if (p->hovered >= 0 && p->hovered < p->geo.count && p->hovered != p->view.active) {
        ls_rectf s = p->geo.segments[p->hovered];
        cui_rect r = { ox + s.x, oy + s.y, s.w, s.h };
        cui_draw_rect(ui, r, CUI_CORNERS(LS_INNER_RADIUS_DIP), ls__c(pal->text, pal->high_contrast ? 0.0f : 0.10f * v));
    }

    /* Accent pill, sliding to the active segment. Slightly stronger on hover. */
    if (p->pill_alpha > 0.0f && p->geo.count > 0) {
        float h = LS_HEIGHT_DIP - 2.0f * LS_PADDING_DIP;
        cui_rect r = { ox + p->pill_x, oy + LS_PADDING_DIP, p->geo.segment_width, h };
        float a = p->pill_alpha * (pal->high_contrast ? 1.0f : 0.88f + 0.12f * v);
        if (!pal->high_contrast && v > 0.0f)
            cui_draw_shadow(ui, r, CUI_CORNERS(LS_INNER_RADIUS_DIP), 6.0f, 0.0f, (cui_vec2){ 0, 1 },
                            ls__c((ls_rgb){ 0, 0, 0 }, 0.18f * v * p->pill_alpha));
        cui_draw_rect(ui, r, CUI_CORNERS(LS_INNER_RADIUS_DIP), ls__c(pal->accent, a));
    }

    /* Labels, centered in their segments. */
    for (int i = 0; i < p->geo.count; i++) {
        const char *s = p->view.labels[i] ? p->view.labels[i] : "";
        int len = (int)strlen(s);
        cui_text_metrics m = cui_measure_text(ui, p->view.font, LS_FONT_SIZE_DIP, s, len);
        ls_rectf seg = p->geo.segments[i];
        float tx = ox + seg.x + (seg.w - m.width) * 0.5f;
        float ty = oy + seg.y + (seg.h - m.line_height) * 0.5f;
        bool active = i == p->view.active;
        cui_color c = active ? ls__c(pal->accent_text, 1.0f)
                             : ls__c(pal->text, pal->high_contrast ? 1.0f : 0.78f + 0.22f * v);
        cui_draw_text(ui, p->view.font, LS_FONT_SIZE_DIP, (cui_vec2){ tx, ty }, c, s, len);
    }
}

ls_frame_result ls_ui_frame(cui_ctx *ui, const ls_view *view) {
    ls_frame_result res = { -1, -1, 0.0f, 255 };

    /* Paint data lives in CUI's frame arena. The canvas copies only the pointer
     * and paints at cui_end_frame, after the animated values below are set. */
    ls__paint *p = cui_frame_alloc(ui, sizeof *p);
    ls__paint local;
    if (!p) { memset(&local, 0, sizeof local); }
    ls__paint *paint = p;                  /* NULL: nothing to paint (arena full) */
    if (!p) p = &local;
    p->view = *view;
    ls_ui_measure(ui, view, &p->geo);

    cui_canvas_result c = cui_canvas(ui, "ls.capsule", CUI_PX(p->geo.width), CUI_PX(p->geo.height),
                                     ls__paint_capsule, &paint, sizeof paint);
    cui_vec2 m = cui_mouse_pos(ui);
    int hit = c.hovered ? ls_hit_segment(&p->geo, m.x - c.rect.x, m.y - c.rect.y) : -1;

    float target_v = (c.hovered || view->palette.high_contrast) ? 1.0f : 0.0f;
    float v = cui_animate_spring(ui, cui_make_id(ui, "ls.visibility"), target_v, LS_HOVER_DURATION, 0.0f);
    p->visibility = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;

    bool known = view->active >= 0 && view->active < p->geo.count;
    float target_x = known ? p->geo.segments[view->active].x : (p->geo.count ? p->geo.segments[0].x : 0.0f);
    p->pill_x = cui_animate_spring(ui, cui_make_id(ui, "ls.pill"), target_x, LS_SWITCH_DURATION, 0.0f);
    float pa = cui_animate_spring(ui, cui_make_id(ui, "ls.pill.alpha"), known ? 1.0f : 0.0f, LS_SWITCH_DURATION, 0.0f);
    p->pill_alpha = pa < 0.0f ? 0.0f : pa > 1.0f ? 1.0f : pa;
    p->hovered = hit;

    res.hovered = hit;
    res.clicked = c.clicked ? hit : -1;
    res.visibility = p->visibility;
    float opacity = view->palette.high_contrast ? 1.0f : LS_IDLE_OPACITY + (1.0f - LS_IDLE_OPACITY) * p->visibility;
    res.window_alpha = (uint8_t)(opacity * 255.0f + 0.5f);
    return res;
}
