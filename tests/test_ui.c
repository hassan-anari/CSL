/*
 * UI tests: the real capsule code (src/ui.c) drawn by CUI's software renderer,
 * the same path the overlay uses, and checked pixel by pixel.
 *
 * Usage: test_ui <font.ttf> [output directory for preview PNGs]
 */
#include "ls_ui.h"
#include "ls_test.h"

#include <cui/cui_render.h>

#include <stdlib.h>

typedef struct harness {
    cui_ctx *ui;
    cui_sw_renderer *sw;
    cui_font font;
    unsigned char *px;
    int w, h;
    float scale;
    ls_frame_result last;
    ls_geometry geo;
} harness;

static const char *g_font_path;
static const char *g_out_dir;

static ls_palette palette_dark(ls_rgb accent) {
    ls_palette p;
    memset(&p, 0, sizeof p);
    p.accent = accent;
    p.accent_text = ls_text_on(accent);
    p.surface = (ls_rgb){ 32, 32, 32 };
    p.surface_alpha = 200;
    p.text = (ls_rgb){ 255, 255, 255 };
    p.border = (ls_rgb){ 255, 255, 255 };
    p.border_alpha = 30;
    return p;
}

static ls_palette palette_light(ls_rgb accent) {
    ls_palette p = palette_dark(accent);
    p.surface = (ls_rgb){ 243, 243, 243 };
    p.text = (ls_rgb){ 0, 0, 0 };
    p.border = (ls_rgb){ 0, 0, 0 };
    p.border_alpha = 26;
    return p;
}

static bool h_init(harness *h, float scale) {
    memset(h, 0, sizeof *h);
    h->sw = cui_sw_create();
    cui_sw_set_threads(h->sw, 1);
    h->ui = cui_create(&(cui_ctx_desc){ .renderer = cui_sw_iface(h->sw), .no_default_fonts = true });
    h->font = cui_font_load_file(h->ui, g_font_path);
    if (h->font < 0) return false;
    cui_font_set_role(h->ui, CUI_FONT_BODY, h->font);
    h->scale = scale;
    return true;
}

static void h_free(harness *h) {
    free(h->px);
    cui_destroy(h->ui);
    cui_sw_destroy(h->sw);
}

/* One frame, rendered into h->px (RGBA, premultiplied). */
static void h_frame(harness *h, ls_view *v, float dt) {
    v->font = h->font;
    ls_ui_apply_settings(h->ui, &v->palette);
    ls_ui_measure(h->ui, v, &h->geo);
    cui_set_viewport(h->ui, h->geo.width, h->geo.height, h->scale);
    cui_begin_frame(h->ui, dt);
    h->last = ls_ui_frame(h->ui, v);
    cui_end_frame(h->ui);
    const cui_draw_data *dd = cui_get_draw_data(h->ui);
    if (dd->width_px != h->w || dd->height_px != h->h) {
        free(h->px);
        h->w = dd->width_px; h->h = dd->height_px;
        h->px = calloc((size_t)h->w * (size_t)h->h, 4);
    }
    cui_sw_render(h->sw, dd, h->px, h->w, h->h, h->w * 4, CUI_SW_RGBA);
}

static void h_settle(harness *h, ls_view *v) {
    for (int i = 0; i < 120; i++) h_frame(h, v, 1.0f / 60.0f);
}

static const unsigned char *h_px(harness *h, float x_dip, float y_dip) {
    int x = (int)(x_dip * h->scale), y = (int)(y_dip * h->scale);
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= h->w) x = h->w - 1;
    if (y >= h->h) y = h->h - 1;
    return h->px + ((size_t)y * (size_t)h->w + (size_t)x) * 4;
}

static int near_rgb(const unsigned char *p, ls_rgb c, int tol) {
    return abs(p[0] - c.r) <= tol && abs(p[1] - c.g) <= tol && abs(p[2] - c.b) <= tol;
}

/* Writes the capsule composited at its window opacity over a desktop-like
 * gradient, as Windows would show the layered window. */
static void h_png(harness *h, const char *name) {
    if (!g_out_dir) return;
    int pad = (int)(12 * h->scale), W = h->w + 2 * pad, H = h->h + 2 * pad;
    unsigned char *img = malloc((size_t)W * (size_t)H * 4);
    float k = (float)h->last.window_alpha / 255.0f;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        unsigned char *o = img + ((size_t)y * W + x) * 4;
        float t = (float)x / (float)W, u = (float)y / (float)H;
        float bg[3] = { 40 + 150 * t, 90 + 60 * u, 160 - 80 * t };
        int sx = x - pad, sy = y - pad;
        float src[4] = { 0, 0, 0, 0 };
        if (sx >= 0 && sy >= 0 && sx < h->w && sy < h->h) {
            const unsigned char *s = h->px + ((size_t)sy * h->w + sx) * 4;
            for (int c = 0; c < 4; c++) src[c] = s[c] * k;
        }
        for (int c = 0; c < 3; c++) o[c] = (unsigned char)(src[c] + bg[c] * (1.0f - src[3] / 255.0f) + 0.5f);
        o[3] = 255;
    }
    char path[1024];
    snprintf(path, sizeof path, "%s/%s.png", g_out_dir, name);
    cui_write_png(path, img, W, H, W * 4);
    free(img);
}

static ls_view view2(int active, ls_palette pal) {
    ls_view v;
    memset(&v, 0, sizeof v);
    v.count = 2;
    v.labels[0] = "EN"; v.labels[1] = "FA";
    v.active = active;
    v.palette = pal;
    return v;
}

static const ls_rgb ACCENT_BLUE = { 0, 120, 212 };
static const ls_rgb ACCENT_LIGHT = { 153, 235, 255 };
static const ls_rgb ACCENT_GREEN = { 16, 124, 16 };

TEST(transparent_corners_at_every_dpi) {
    float scales[] = { 1.0f, 1.25f, 1.5f, 1.75f, 2.0f };
    for (int i = 0; i < 5; i++) {
        harness h;
        CHECK(h_init(&h, scales[i]));
        ls_view v = view2(0, palette_dark(ACCENT_BLUE));
        h_settle(&h, &v);
        CHECK(h.w == ls_dip_to_px(112, scales[i]));
        CHECK(h.h == ls_dip_to_px(34, scales[i]));
        /* the four corner pixels lie outside the rounded capsule: fully transparent */
        CHECK(h.px[3] == 0);
        CHECK(h.px[((size_t)h.w - 1) * 4 + 3] == 0);
        CHECK(h.px[((size_t)(h.h - 1) * h.w) * 4 + 3] == 0);
        CHECK(h.px[((size_t)(h.h - 1) * h.w + h.w - 1) * 4 + 3] == 0);
        /* inside the capsule there is something to click */
        CHECK(h_px(&h, 56, 17)[3] > 0);
        /* premultiplied: no channel above alpha anywhere */
        int bad = 0;
        for (int p = 0; p < h.w * h.h; p++) {
            const unsigned char *q = h.px + (size_t)p * 4;
            if (q[0] > q[3] + 1 || q[1] > q[3] + 1 || q[2] > q[3] + 1) bad++;
        }
        CHECK(bad == 0);
        h_free(&h);
    }
}

TEST(active_segment_uses_accent) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(1, palette_dark(ACCENT_BLUE));
    cui_input_mouse_move(h.ui, 20, 17);   /* hover: pill at full strength */
    h_settle(&h, &v);
    ls_rectf a = h.geo.segments[1], b = h.geo.segments[0];
    /* sample beside the label, inside the pill */
    CHECK(near_rgb(h_px(&h, a.x + 6, a.y + a.h / 2), ACCENT_BLUE, 3));
    CHECK(h_px(&h, a.x + 6, a.y + a.h / 2)[3] == 255);
    CHECK(!near_rgb(h_px(&h, b.x + 6, b.y + b.h / 2), ACCENT_BLUE, 40));
    h_png(&h, "capsule-dark-hover-fa");
    h_free(&h);
}

TEST(accent_change_repaints) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    cui_input_mouse_move(h.ui, 100, 17);
    h_settle(&h, &v);
    ls_rectf a = h.geo.segments[0];
    CHECK(near_rgb(h_px(&h, a.x + 6, 17), ACCENT_BLUE, 3));
    v.palette = palette_dark(ACCENT_GREEN);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(near_rgb(h_px(&h, a.x + 6, 17), ACCENT_GREEN, 3));
    h_free(&h);
}

TEST(light_and_dark_surfaces) {
    harness hd, hl;
    CHECK(h_init(&hd, 1.0f));
    CHECK(h_init(&hl, 1.0f));
    ls_view vd = view2(0, palette_dark(ACCENT_BLUE)), vl = view2(0, palette_light(ACCENT_BLUE));
    h_settle(&hd, &vd);
    h_settle(&hl, &vl);
    /* inactive segment area shows the surface; unpremultiply for comparison */
    const unsigned char *d = h_px(&hd, 60, 8), *l = h_px(&hl, 60, 8);
    CHECK(d[3] > 0 && l[3] > 0);
    CHECK(d[0] * 255 / d[3] < 80);
    CHECK(l[0] * 255 / l[3] > 200);
    h_png(&hd, "capsule-dark-idle-en");
    h_png(&hl, "capsule-light-idle-en");
    h_free(&hd); h_free(&hl);
}

TEST(accent_text_contrast) {
    harness h;
    CHECK(h_init(&h, 2.0f));
    ls_palette pal = palette_dark(ACCENT_LIGHT);
    CHECK(pal.accent_text.r == 0);           /* bright accent: black text */
    ls_view v = view2(0, pal);
    cui_input_mouse_move(h.ui, 100, 17);
    h_settle(&h, &v);
    /* the darkest pixel in the active segment is the label, and it is dark */
    ls_rectf s = h.geo.segments[0];
    int darkest = 255;
    for (float y = s.y + 4; y < s.y + s.h - 4; y += 0.5f)
        for (float x = s.x + 10; x < s.x + s.w - 10; x += 0.5f) {
            const unsigned char *p = h_px(&h, x, y);
            if (p[3] == 255 && p[0] < darkest) darkest = p[0];
        }
    CHECK(darkest < 60);
    h_png(&h, "capsule-light-accent-200pct");
    h_free(&h);
}

TEST(hover_fades_in_about_150ms_then_idles) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_settle(&h, &v);
    CHECK(h.last.window_alpha == (uint8_t)(LS_IDLE_OPACITY * 255 + 0.5f));
    CHECK(!cui_needs_redraw(h.ui));
    cui_input_mouse_move(h.ui, 30, 17);
    float t = 0, t95 = -1;
    for (int i = 0; i < 60; i++) {
        h_frame(&h, &v, 1.0f / 60.0f);
        t += 1.0f / 60.0f;
        if (t95 < 0 && h.last.visibility >= 0.95f) t95 = t;
        if (!cui_needs_redraw(h.ui)) break;
    }
    printf("    hover reaches 95%% after %.0f ms, settles after %.0f ms\n", t95 * 1000, t * 1000);
    CHECK(t95 >= 0.08f && t95 <= 0.20f);
    CHECK(t <= 0.35f);
    CHECK(h.last.window_alpha == 255);
    CHECK(!cui_needs_redraw(h.ui));
    /* leave: back to idle */
    cui_input_mouse_leave(h.ui);
    for (int i = 0; i < 60 && (i == 0 || cui_needs_redraw(h.ui)); i++) h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.window_alpha == (uint8_t)(LS_IDLE_OPACITY * 255 + 0.5f));
    h_free(&h);
}

TEST(no_rendering_while_idle) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_settle(&h, &v);
    CHECK(!cui_needs_redraw(h.ui));
    CHECK(cui_next_wakeup(h.ui) < 0);   /* no timer: the host sleeps until an event */
    h_free(&h);
}

TEST(reduced_motion_snaps) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    v.palette.reduced_motion = true;
    h_settle(&h, &v);
    cui_input_mouse_move(h.ui, 30, 17);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.window_alpha == 255);
    v.active = 1;
    h_frame(&h, &v, 1.0f / 60.0f);
    ls_rectf a = h.geo.segments[1];
    CHECK(near_rgb(h_px(&h, a.x + 6, 17), ACCENT_BLUE, 3));
    CHECK(!cui_needs_redraw(h.ui));
    h_free(&h);
}

TEST(switch_animates_pill_then_stops) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    cui_input_mouse_move(h.ui, 110, 17);
    h_settle(&h, &v);
    v.active = 1;
    h_frame(&h, &v, 1.0f / 60.0f);
    ls_rectf a = h.geo.segments[1];
    /* one frame in, the pill is still travelling: far edge of FA not yet accent */
    CHECK(!near_rgb(h_px(&h, a.x + a.w - 8, 17), ACCENT_BLUE, 3));
    CHECK(cui_needs_redraw(h.ui));
    int frames = 1;
    while (cui_needs_redraw(h.ui) && frames < 120) { h_frame(&h, &v, 1.0f / 60.0f); frames++; }
    printf("    accent pill settles in %d frames (%.0f ms)\n", frames, frames * 1000.0 / 60.0);
    CHECK(frames < 40);
    CHECK(near_rgb(h_px(&h, a.x + a.w - 8, 17), ACCENT_BLUE, 3));
    h_free(&h);
}

TEST(unknown_layout_shows_no_accent) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(-1, palette_dark(ACCENT_BLUE));
    h_settle(&h, &v);
    int accent_px = 0;
    for (int p = 0; p < h.w * h.h; p++) if (near_rgb(h.px + (size_t)p * 4, ACCENT_BLUE, 10) && h.px[p * 4 + 3] > 200) accent_px++;
    CHECK(accent_px == 0);
    h_free(&h);
}

TEST(click_reports_segment) {
    harness h;
    CHECK(h_init(&h, 1.5f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_settle(&h, &v);
    float x = h.geo.segments[1].x + 20;
    cui_input_mouse_move(h.ui, x, 17);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.hovered == 1);
    cui_input_mouse_button(h.ui, CUI_MOUSE_LEFT, true);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.clicked == -1);
    cui_input_mouse_button(h.ui, CUI_MOUSE_LEFT, false);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.clicked == 1);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.clicked == -1);
    h_free(&h);
}

TEST(dynamic_width_three_and_four_languages) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(2, palette_dark(ACCENT_BLUE));
    v.count = 3; v.labels[2] = "DE";
    h_settle(&h, &v);
    CHECK(h.w == 8 + 3 * 51 + 4);
    h_png(&h, "capsule-three-idle-de");
    v.count = 4; v.labels[3] = "FR";
    cui_input_mouse_move(h.ui, 10, 17);
    h_settle(&h, &v);
    CHECK(h.w == 8 + 4 * 51 + 6);
    CHECK(h.px[3] == 0);
    h_png(&h, "capsule-four-hover-fr");
    /* duplicated languages: wider labels widen the segments, nothing overlaps */
    v.count = 3; v.labels[0] = "EN-US"; v.labels[1] = "EN-GB"; v.labels[2] = "FA"; v.active = 0;
    h_settle(&h, &v);
    CHECK(h.geo.segment_width >= 51);
    h_png(&h, "capsule-duplicate-languages");
    h_free(&h);
}

TEST(high_contrast_is_opaque) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_palette pal = palette_dark((ls_rgb){ 26, 235, 255 });
    pal.high_contrast = true;
    pal.surface = (ls_rgb){ 0, 0, 0 }; pal.surface_alpha = 255;
    pal.border = (ls_rgb){ 255, 255, 255 }; pal.border_alpha = 255;
    ls_view v = view2(0, pal);
    h_settle(&h, &v);
    CHECK(h.last.window_alpha == 255);
    CHECK(h_px(&h, 60, 8)[3] == 255);
    h_png(&h, "capsule-high-contrast");
    h_free(&h);
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: test_ui <font.ttf> [png dir]\n"); return 2; }
    g_font_path = argv[1];
    g_out_dir = argc > 2 ? argv[2] : NULL;
    RUN(transparent_corners_at_every_dpi);
    RUN(active_segment_uses_accent);
    RUN(accent_change_repaints);
    RUN(light_and_dark_surfaces);
    RUN(accent_text_contrast);
    RUN(hover_fades_in_about_150ms_then_idles);
    RUN(no_rendering_while_idle);
    RUN(reduced_motion_snaps);
    RUN(switch_animates_pill_then_stops);
    RUN(unknown_layout_shows_no_accent);
    RUN(click_reports_segment);
    RUN(dynamic_width_three_and_four_languages);
    RUN(high_contrast_is_opaque);
    return TEST_SUMMARY();
}
