/*
 * UI tests: the real capsule code (src/ui.c) drawn by CUI's software renderer,
 * the same path the overlay uses, and checked pixel by pixel.
 *
 * Usage: test_ui <font.ttf> [output directory for preview PNGs]
 */
#include "ls_ui.h"
#include "ls_test.h"

#include <cui/cui_render.h>

#include <math.h>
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
    float cw, ch;
    ls_island island;
} harness;

static const char *g_font_path;
static const char *g_fa_font_path;   /* a font with Persian glyphs (fallback), optional */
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
    if (g_fa_font_path) {
        cui_font fa = cui_font_load_file(h->ui, g_fa_font_path);
        if (fa >= 0 && fa != h->font) cui_font_add_fallback(h->ui, h->font, fa);
    }
    h->scale = scale;
    ls_island_init(&h->island);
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
    ls_ui_canvas_size(h->ui, v, &h->cw, &h->ch);
    cui_set_viewport(h->ui, h->cw, h->ch, h->scale);
    cui_begin_frame(h->ui, dt);
    h->last = ls_ui_frame(h->ui, v, &h->island, true);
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

/* Runs frames until nothing moves and no timer is pending (max 3 s). Returns seconds. */
static float h_run_until_idle(harness *h, ls_view *v) {
    float t = 0;
    for (int i = 0; i < 180; i++) {
        h_frame(h, v, 1.0f / 60.0f);
        t += 1.0f / 60.0f;
        if (!cui_needs_redraw(h->ui) && h->last.wake_after < 0) break;
    }
    return t;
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

/* Expanded segment i in canvas coordinates (DIP). */
static ls_rectf h_seg(harness *h, int i) {
    ls_rectf s = h->geo.segments[i];
    s.x += (h->cw - h->geo.width) * 0.5f;
    return s;
}

/* Inside the island's shape (as the native region is built), in px, with `slack` px. */
static bool h_in_shape(harness *h, int x, int y, float slack) {
    float s = h->scale;
    ls_rectf is = h->last.island;
    float l = is.x * s - slack, r = (is.x + is.w) * s + slack, b = is.h * s + slack, rad = h->last.island_radius * s;
    if (x + 0.5f < l || x + 0.5f > r || y + 0.5f > b) return false;
    float cy = b - slack - rad;
    float px = x + 0.5f, py = y + 0.5f;
    if (py <= cy) return true;
    float cx = px < l + slack + rad ? l + slack + rad : (px > r - slack - rad ? r - slack - rad : px);
    float dx = px - cx, dy = py - cy;
    return dx * dx + dy * dy <= (rad + slack) * (rad + slack);
}

/* Pixels with any alpha outside the island's shape: they would be clipped by
 * the region (invisible) or, worse, a sign the region and drawing disagree. */
static int h_outside_pixels(harness *h) {
    int n = 0;
    for (int y = 0; y < h->h; y++)
        for (int x = 0; x < h->w; x++)
            if (h->px[((size_t)y * h->w + x) * 4 + 3] > 8 && !h_in_shape(h, x, y, 2.0f * h->scale)) {
                if (n < 3 && getenv("LS_DEBUG")) printf("      outside px (%d,%d) a=%d\n", x, y, h->px[((size_t)y * h->w + x) * 4 + 3]);
                n++;
            }
    return n;
}

static int h_premul_violations(harness *h) {
    int bad = 0;
    for (int p = 0; p < h->w * h->h; p++) {
        const unsigned char *q = h->px + (size_t)p * 4;
        if (q[0] > q[3] + 1 || q[1] > q[3] + 1 || q[2] > q[3] + 1) bad++;
    }
    return bad;
}

/* Writes the island composited over a desktop-like gradient, clipped to the
 * island region, as Windows shows the layered window at the top of a screen. */
static void h_png(harness *h, const char *name) {
    if (!g_out_dir) return;
    int pad = (int)(16 * h->scale), W = h->w + 2 * pad, H = h->h + pad;
    unsigned char *img = malloc((size_t)W * (size_t)H * 4);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        unsigned char *o = img + ((size_t)y * W + x) * 4;
        float t = (float)x / (float)W, u = (float)y / (float)H;
        float bg[3] = { 40 + 150 * t, 90 + 60 * u, 160 - 80 * t };
        int sx = x - pad, sy = y;
        float src[4] = { 0, 0, 0, 0 };
        if (sx >= 0 && sy >= 0 && sx < h->w && sy < h->h && h_in_shape(h, sx, sy, 1.0f)) {
            const unsigned char *s = h->px + ((size_t)sy * h->w + sx) * 4;
            for (int c = 0; c < 4; c++) src[c] = s[c];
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

static void h_hover_island(harness *h) { cui_input_mouse_move(h->ui, h->cw * 0.5f, 12); }

static void h_expand(harness *h, ls_view *v) {
    h_settle(h, v);
    h_hover_island(h);
    h_settle(h, v);
}

static const ls_rgb ACCENT_BLUE = { 0, 120, 212 };
static const ls_rgb ACCENT_LIGHT = { 153, 235, 255 };
static const ls_rgb ACCENT_GREEN = { 16, 124, 16 };

TEST(collapsed_island_at_every_dpi) {
    float scales[] = { 1.0f, 1.25f, 1.5f, 1.75f, 2.0f };
    for (int i = 0; i < 5; i++) {
        harness h;
        CHECK(h_init(&h, scales[i]));
        ls_view v = view2(0, palette_dark(ACCENT_BLUE));
        h_settle(&h, &v);
        CHECK(h.last.state == LS_ISLAND_COLLAPSED);
        CHECK_NEAR(h.last.island.w, 70, 0.01);
        CHECK_NEAR(h.last.island.h, 30, 0.01);
        CHECK_NEAR(h.last.island.y, 0, 0.001);                         /* attached to the top */
        CHECK_NEAR(h.last.island.x + h.last.island.w / 2, h.cw / 2, 0.01);  /* centered */
        CHECK(h.w == ls_dip_to_px(162, scales[i]));                    /* window: room for the expanded state */
        CHECK(h.h == ls_dip_to_px(46, scales[i]));
        /* top edge is solid (no gap to the screen edge), lower corners transparent */
        CHECK(h_px(&h, h.cw / 2, 0.2f)[3] > 0);
        CHECK(h_px(&h, h.last.island.x + 0.6f, 29.4f)[3] == 0);
        CHECK(h_px(&h, h.last.island.x + 69.4f, 29.4f)[3] == 0);
        /* nothing outside the island: the region hides nothing that is drawn */
        CHECK(h_outside_pixels(&h) == 0);
        CHECK(h_premul_violations(&h) == 0);
        if (i == 0) h_png(&h, "island-collapsed-en");
        if (i == 4) h_png(&h, "island-collapsed-en-200pct");
        h_free(&h);
    }
}

TEST(collapsed_shows_only_the_active_language_in_accent) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(1, palette_dark(ACCENT_BLUE));
    h_settle(&h, &v);
    /* the pill fills the island: accent beside the label */
    float cx = h.cw / 2;
    CHECK(near_rgb(h_px(&h, cx - 24, 15), ACCENT_BLUE, 3));
    CHECK(h_px(&h, cx - 24, 15)[3] == 255);
    /* inactive segments are hidden: where EN sits when expanded, nothing is drawn */
    ls_rectf en = h_seg(&h, 0);
    CHECK(h_px(&h, en.x + 6, en.y + en.h / 2)[3] == 0);
    /* the label is drawn in the accent text color inside the pill */
    int label = 0;
    for (float y = 8; y < 22; y += 0.5f)
        for (float x = cx - 14; x < cx + 14; x += 0.5f)
            if (near_rgb(h_px(&h, x, y), v.palette.accent_text, 40)) label++;
    CHECK(label > 10);
    CHECK(ls_contrast(v.palette.accent_text, ACCENT_BLUE) >= 4.5f);
    h_png(&h, "island-collapsed-fa");
    h_free(&h);
}

TEST(hover_expands_in_about_200ms) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_settle(&h, &v);
    CHECK(!cui_needs_redraw(h.ui));
    h_hover_island(&h);
    float t = 0, t95 = -1;
    int bad_frames = 0;
    for (int i = 0; i < 90; i++) {
        h_frame(&h, &v, 1.0f / 60.0f);
        t += 1.0f / 60.0f;
        if (t95 < 0 && h.last.progress >= 0.95f) t95 = t;
        /* width grows from the center, height from the top, shapes agree every frame */
        if (fabsf(h.last.island.x + h.last.island.w / 2 - h.cw / 2) > 0.01f || h.last.island.y != 0.0f) bad_frames++;
        if (h_outside_pixels(&h) != 0) bad_frames++;
        if (i == 5) h_png(&h, "island-expanding");
        if (!cui_needs_redraw(&*h.ui) && h.last.wake_after < 0) break;
    }
    printf("    expansion reaches 95%% after %.0f ms, settles after %.0f ms\n", t95 * 1000, t * 1000);
    CHECK(bad_frames == 0);
    CHECK(t95 >= 0.12f && t95 <= 0.30f);
    CHECK(t <= 0.50f);
    CHECK(h.last.state == LS_ISLAND_EXPANDED);
    CHECK_NEAR(h.last.island.w, 162, 0.05);
    CHECK_NEAR(h.last.island.h, 46, 0.05);
    CHECK_NEAR(h.last.island_radius, 23, 0.05);
    CHECK(!cui_needs_redraw(h.ui));
    h_png(&h, "island-expanded-en");
    h_free(&h);
}

TEST(leave_collapses_after_delay_then_idles) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_expand(&h, &v);
    CHECK(h.last.state == LS_ISLAND_EXPANDED);
    cui_input_mouse_leave(h.ui);
    float t = 0;
    for (int i = 0; i < 9; i++) { h_frame(&h, &v, 1.0f / 60.0f); t += 1.0f / 60.0f; }   /* 150 ms */
    CHECK(h.last.progress > 0.99f);                     /* still open: the delay protects it */
    CHECK(h.last.wake_after > 0);
    float rest = h_run_until_idle(&h, &v);
    printf("    collapsed %.0f ms after leaving\n", (t + rest) * 1000);
    CHECK(h.last.state == LS_ISLAND_COLLAPSED);
    CHECK_NEAR(h.last.island.w, 70, 0.05);
    CHECK(!cui_needs_redraw(h.ui));
    CHECK(cui_next_wakeup(h.ui) < 0);                   /* back to sleeping */
    h_free(&h);
}

TEST(reentry_during_collapse_reverses_smoothly) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_expand(&h, &v);
    cui_input_mouse_leave(h.ui);
    for (int i = 0; i < 16; i++) h_frame(&h, &v, 1.0f / 60.0f);   /* past the delay, collapsing */
    CHECK(h.last.state == LS_ISLAND_COLLAPSING);
    float p0 = h.last.progress;
    CHECK(p0 < 0.99f && p0 > 0.05f);
    h_hover_island(&h);
    float prev = p0, max_jump = 0;
    bool rising = true;
    for (int i = 0; i < 40; i++) {
        h_frame(&h, &v, 1.0f / 60.0f);
        float d = h.last.progress - prev;
        if (fabsf(d) > max_jump) max_jump = fabsf(d);
        if (i > 3 && d < -0.001f) rising = false;
        prev = h.last.progress;
    }
    CHECK(rising);
    CHECK(max_jump < 0.25f);                            /* no snap back */
    CHECK(h.last.state == LS_ISLAND_EXPANDED);
    /* rapid in/out flicker never leaves stray pixels or a stuck state */
    for (int k = 0; k < 6; k++) {
        if (k % 2) h_hover_island(&h); else cui_input_mouse_leave(h.ui);
        for (int i = 0; i < 5; i++) { h_frame(&h, &v, 1.0f / 60.0f); CHECK(h_outside_pixels(&h) == 0); }
    }
    cui_input_mouse_leave(h.ui);
    h_run_until_idle(&h, &v);
    CHECK(h.last.state == LS_ISLAND_COLLAPSED);
    h_free(&h);
}

TEST(active_segment_uses_accent) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(1, palette_dark(ACCENT_BLUE));
    h_expand(&h, &v);
    ls_rectf a = h_seg(&h, 1), b = h_seg(&h, 0);
    CHECK(near_rgb(h_px(&h, a.x + 8, a.y + a.h / 2), ACCENT_BLUE, 3));
    CHECK(h_px(&h, a.x + 8, a.y + a.h / 2)[3] == 255);
    CHECK(!near_rgb(h_px(&h, b.x + 8, b.y + b.h / 2), ACCENT_BLUE, 40));
    h_png(&h, "island-expanded-fa");
    h_free(&h);
}

TEST(accent_change_repaints) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_settle(&h, &v);
    float cx = h.cw / 2;
    CHECK(near_rgb(h_px(&h, cx - 24, 15), ACCENT_BLUE, 3));
    v.palette = palette_dark(ACCENT_GREEN);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(near_rgb(h_px(&h, cx - 24, 15), ACCENT_GREEN, 3));
    h_png(&h, "island-collapsed-green-accent");
    h_free(&h);
}

TEST(light_and_dark_surfaces) {
    harness hd, hl;
    CHECK(h_init(&hd, 1.0f));
    CHECK(h_init(&hl, 1.0f));
    ls_view vd = view2(0, palette_dark(ACCENT_BLUE)), vl = view2(0, palette_light(ACCENT_BLUE));
    h_expand(&hd, &vd);
    h_expand(&hl, &vl);
    ls_rectf s = h_seg(&hd, 1);
    const unsigned char *d = h_px(&hd, s.x + 6, 3), *l = h_px(&hl, s.x + 6, 3);
    CHECK(d[3] > 0 && l[3] > 0);
    CHECK(d[0] * 255 / d[3] < 80);
    CHECK(l[0] * 255 / l[3] > 200);
    h_png(&hd, "island-dark-expanded");
    h_png(&hl, "island-light-expanded");
    h_free(&hd); h_free(&hl);
}

TEST(accent_text_contrast) {
    harness h;
    CHECK(h_init(&h, 2.0f));
    ls_palette pal = palette_dark(ACCENT_LIGHT);
    CHECK(pal.accent_text.r == 0);           /* bright accent: black text */
    ls_view v = view2(0, pal);
    h_settle(&h, &v);
    float cx = h.cw / 2;
    int darkest = 255;
    for (float y = 8; y < 22; y += 0.5f)
        for (float x = cx - 14; x < cx + 14; x += 0.5f) {
            const unsigned char *p = h_px(&h, x, y);
            if (p[3] == 255 && p[0] < darkest) darkest = p[0];
        }
    CHECK(darkest < 60);
    h_png(&h, "island-light-accent-200pct");
    h_free(&h);
}

TEST(no_rendering_while_idle) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_settle(&h, &v);
    CHECK(!cui_needs_redraw(h.ui));
    CHECK(cui_next_wakeup(h.ui) < 0);   /* no timer: the host sleeps until an event */
    h_expand(&h, &v);
    CHECK(!cui_needs_redraw(h.ui));     /* expanded and still: also idle */
    CHECK(cui_next_wakeup(h.ui) < 0);
    h_free(&h);
}

TEST(reduced_motion_snaps) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    v.palette.reduced_motion = true;
    h_settle(&h, &v);
    h_hover_island(&h);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.progress > 0.999f);
    v.active = 1;
    h_frame(&h, &v, 1.0f / 60.0f);
    ls_rectf a = h_seg(&h, 1);
    CHECK(near_rgb(h_px(&h, a.x + 8, a.y + a.h / 2), ACCENT_BLUE, 3));
    CHECK(!cui_needs_redraw(h.ui));
    cui_input_mouse_leave(h.ui);
    h_run_until_idle(&h, &v);            /* the collapse delay still applies, then it snaps */
    CHECK(h.last.progress < 0.001f);
    h_free(&h);
}

TEST(switch_animates_pill_then_stops) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_expand(&h, &v);
    v.active = 1;
    h_frame(&h, &v, 1.0f / 60.0f);
    ls_rectf a = h_seg(&h, 1);
    CHECK(!near_rgb(h_px(&h, a.x + a.w - 8, a.y + a.h / 2), ACCENT_BLUE, 3));
    CHECK(cui_needs_redraw(h.ui));
    int frames = 1;
    while (cui_needs_redraw(h.ui) && frames < 120) { h_frame(&h, &v, 1.0f / 60.0f); frames++; }
    printf("    accent pill settles in %d frames (%.0f ms)\n", frames, frames * 1000.0 / 60.0);
    CHECK(frames < 40);
    CHECK(near_rgb(h_px(&h, a.x + a.w - 8, a.y + a.h / 2), ACCENT_BLUE, 3));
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
    CHECK(h_px(&h, h.cw / 2, 15)[3] > 0);   /* still a visible island */
    h_free(&h);
}

TEST(clicks_and_right_clicks_report_segments) {
    harness h;
    CHECK(h_init(&h, 1.5f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_settle(&h, &v);
    /* while collapsed, a click on the island opens it but switches nothing */
    h_hover_island(&h);
    cui_input_mouse_button(h.ui, CUI_MOUSE_LEFT, true);
    h_frame(&h, &v, 1.0f / 60.0f);
    cui_input_mouse_button(h.ui, CUI_MOUSE_LEFT, false);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.clicked == -1);
    h_settle(&h, &v);
    ls_rectf s1 = h_seg(&h, 1);
    cui_input_mouse_move(h.ui, s1.x + 20, s1.y + s1.h / 2);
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
    cui_input_mouse_button(h.ui, CUI_MOUSE_RIGHT, true);
    h_frame(&h, &v, 1.0f / 60.0f);
    cui_input_mouse_button(h.ui, CUI_MOUSE_RIGHT, false);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.right_clicked == 1);
    CHECK(h.last.clicked == -1);
    h_free(&h);
}

TEST(dynamic_width_three_and_four_languages) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(2, palette_dark(ACCENT_BLUE));
    v.count = 3; v.labels[2] = "DE";
    h_expand(&h, &v);
    CHECK_NEAR(h.last.island.w, 14 + 3 * 73 + 4, 0.05);
    CHECK(h_outside_pixels(&h) == 0);
    h_png(&h, "island-three-expanded-de");
    v.count = 4; v.labels[3] = "FR";
    h_settle(&h, &v);
    CHECK_NEAR(h.last.island.w, 14 + 4 * 73 + 6, 0.05);
    CHECK_NEAR(h.last.island.x + h.last.island.w / 2, h.cw / 2, 0.01);
    h_png(&h, "island-four-expanded");
    v.count = 3; v.labels[0] = "EN-US"; v.labels[1] = "EN-GB"; v.labels[2] = "FA"; v.active = 0;
    h_settle(&h, &v);
    CHECK(h.geo.segment_width >= 73);
    h_png(&h, "island-duplicate-languages");
    cui_input_mouse_leave(h.ui);
    h_run_until_idle(&h, &v);
    CHECK(h.last.island.w >= 70);              /* collapsed pill fits "EN-US" */
    h_png(&h, "island-collapsed-en-us");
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
    h_expand(&h, &v);
    ls_rectf s = h_seg(&h, 1);
    CHECK(h_px(&h, s.x + 6, 3)[3] == 255);
    h_png(&h, "island-high-contrast");
    h_free(&h);
}


static ls_view view_suggestion(const char *orig, const char *corr) {
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    v.notice.kind = LS_NOTICE_SUGGESTION;
    v.notice.from_label = "EN"; v.notice.to_label = "FA";
    v.notice.original = orig; v.notice.corrected = corr;
    return v;
}

TEST(suggestion_surface_opens_from_the_island) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_settle(&h, &v);
    ls_view s = view_suggestion("sghl lk nhvl thvsd ld k,dsl", "سلام من دارم فارسی می\xE2\x80\x8Cنویسم");
    float t = 0, t95 = -1;
    int bad = 0;
    for (int i = 0; i < 60; i++) {
        h_frame(&h, &s, 1.0f / 60.0f);
        t += 1.0f / 60.0f;
        if (t95 < 0 && h.last.notice_progress >= 0.95f) t95 = t;
        if (h_outside_pixels(&h) != 0) bad++;
        if (fabsf(h.last.island.x + h.last.island.w / 2 - h.cw / 2) > 0.01f || h.last.island.y != 0) bad++;
    }
    printf("    suggestion surface 95%% open after %.0f ms\n", t95 * 1000);
    CHECK(bad == 0);
    CHECK(t95 > 0.1f && t95 < 0.35f);
    CHECK(h.last.state == LS_ISLAND_CORRECTION_SUGGESTION);
    CHECK(h.last.island.w >= LS_NOTICE_MIN_WIDTH_DIP - 0.5f && h.last.island.w <= LS_NOTICE_MAX_WIDTH_DIP + 0.5f);
    CHECK(h.last.island.h > LS_HEIGHT_DIP);
    CHECK(!cui_needs_redraw(h.ui));                    /* settled: no continuous rendering */
    h_png(&h, "island-suggestion-aggregated");
    /* leaving does not close a pending suggestion */
    cui_input_mouse_leave(h.ui);
    h_run_until_idle(&h, &s);
    CHECK(h.last.state == LS_ISLAND_CORRECTION_SUGGESTION);
    h_free(&h);
}

TEST(suggestion_buttons) {
    harness h;
    CHECK(h_init(&h, 1.25f));
    ls_view s = view_suggestion("sghl lk", "سلام من");
    h_settle(&h, &s);
    /* the Apply button is the accent */
    float nx = (h.cw - h.last.island.w) * 0.5f;
    int accent = 0;
    for (float y = h.last.island.h - 34; y < h.last.island.h - 10; y += 1)
        for (float x = nx + h.last.island.w - 70; x < nx + h.last.island.w - 14; x += 1)
            if (near_rgb(h_px(&h, x, y), ACCENT_BLUE, 30)) accent++;
    CHECK(accent > 100);
    h_png(&h, "island-suggestion-fa");
    /* click Apply */
    float ax = nx + h.last.island.w - LS_NOTICE_PAD_DIP - 10, ay = h.last.island.h - 10 - 14;
    cui_input_mouse_move(h.ui, ax, ay);
    h_frame(&h, &s, 1.0f / 60.0f);
    cui_input_mouse_button(h.ui, CUI_MOUSE_LEFT, true);
    h_frame(&h, &s, 1.0f / 60.0f);
    cui_input_mouse_button(h.ui, CUI_MOUSE_LEFT, false);
    h_frame(&h, &s, 1.0f / 60.0f);
    CHECK(h.last.apply && !h.last.dismiss);
    h_frame(&h, &s, 1.0f / 60.0f);
    CHECK(!h.last.apply);
    /* click Dismiss (left of Apply) */
    cui_input_mouse_move(h.ui, ax - 95, ay);
    h_frame(&h, &s, 1.0f / 60.0f);
    cui_input_mouse_button(h.ui, CUI_MOUSE_LEFT, true);
    h_frame(&h, &s, 1.0f / 60.0f);
    cui_input_mouse_button(h.ui, CUI_MOUSE_LEFT, false);
    h_frame(&h, &s, 1.0f / 60.0f);
    CHECK(h.last.dismiss && !h.last.apply);
    /* gone: back to the switcher, the surface shrinks away */
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    cui_input_mouse_leave(h.ui);
    h_run_until_idle(&h, &v);
    CHECK(h.last.notice_progress < 0.001f);
    CHECK(h.last.state == LS_ISLAND_COLLAPSED);
    CHECK_NEAR(h.last.island.w, 70, 0.05);
    h_free(&h);
}

TEST(mixed_and_long_suggestions_stay_bounded) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view s = view_suggestion("sghl API", "سلام API");
    h_settle(&h, &s);
    CHECK(h_outside_pixels(&h) == 0);
    h_png(&h, "island-suggestion-mixed");
    static char lng[2000];
    lng[0] = 0;
    for (int i = 0; i < 30; i++) strcat(lng, "سلام من دارم فارسی می\xE2\x80\x8Cنویسم ");
    ls_view l = view_suggestion("sghl lk nhvl thvsd ld k,dsl ...", lng);
    h_settle(&h, &l);
    CHECK(h.last.island.w <= LS_NOTICE_MAX_WIDTH_DIP + 0.5f);
    CHECK(h.last.island.h < 200);                      /* bounded preview: 3 lines and an ellipsis */
    CHECK(h_outside_pixels(&h) == 0);
    h_png(&h, "island-suggestion-long");
    h_free(&h);
}

TEST(result_surface) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(1, palette_dark(ACCENT_BLUE));
    v.notice.kind = LS_NOTICE_RESULT;
    v.notice.message = "Corrected \xC2\xB7 FA";
    v.notice.success = true;
    h_settle(&h, &v);
    CHECK(h.last.state == LS_ISLAND_CORRECTION_RESULT);
    CHECK(h.last.island.h < LS_HEIGHT_DIP);
    CHECK(h_outside_pixels(&h) == 0);
    h_png(&h, "island-result");
    h_free(&h);
}

TEST(persian_text_is_shaped) {
    if (!g_fa_font_path) { printf("    not run: no Persian font given\n"); return; }
    harness h;
    CHECK(h_init(&h, 1.0f));
    cui_font fa = cui_font_load_file(h.ui, g_fa_font_path);
    CHECK(fa >= 0);
    const char *word = "سلام";
    float joined = cui_measure_text(h.ui, fa, 15, word, (int)strlen(word)).width;
    float isolated = 0;
    const char *letters[] = { "س", "ل", "ا", "م" };
    for (int i = 0; i < 4; i++) isolated += cui_measure_text(h.ui, fa, 15, letters[i], (int)strlen(letters[i])).width;
    printf("    \"سلام\" shaped %.1f DIP, isolated letters %.1f DIP\n", joined, isolated);
    CHECK(joined > 0 && joined < isolated * 0.95f);    /* joining forms are narrower than isolated ones */
    /* ZWNJ breaks the join: می‌نویسم is wider than مینویسم */
    float zw = cui_measure_text(h.ui, fa, 15, "می\xE2\x80\x8Cنویسم", (int)strlen("می\xE2\x80\x8Cنویسم")).width;
    float nz = cui_measure_text(h.ui, fa, 15, "مینویسم", (int)strlen("مینویسم")).width;
    CHECK(zw > nz);
    h_free(&h);
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: test_ui <font.ttf> [png dir]\n"); return 2; }
    g_font_path = argv[1];
    g_out_dir = argc > 2 ? argv[2] : NULL;
    g_fa_font_path = argc > 3 ? argv[3] : NULL;
    RUN(collapsed_island_at_every_dpi);
    RUN(collapsed_shows_only_the_active_language_in_accent);
    RUN(hover_expands_in_about_200ms);
    RUN(leave_collapses_after_delay_then_idles);
    RUN(reentry_during_collapse_reverses_smoothly);
    RUN(active_segment_uses_accent);
    RUN(accent_change_repaints);
    RUN(light_and_dark_surfaces);
    RUN(accent_text_contrast);
    RUN(no_rendering_while_idle);
    RUN(reduced_motion_snaps);
    RUN(switch_animates_pill_then_stops);
    RUN(unknown_layout_shows_no_accent);
    RUN(clicks_and_right_clicks_report_segments);
    RUN(dynamic_width_three_and_four_languages);
    RUN(high_contrast_is_opaque);
    RUN(suggestion_surface_opens_from_the_island);
    RUN(suggestion_buttons);
    RUN(mixed_and_long_suggestions_stay_bounded);
    RUN(result_surface);
    RUN(persian_text_is_shaped);
    return TEST_SUMMARY();
}
