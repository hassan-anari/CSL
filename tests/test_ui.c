/*
 * UI tests: the real island code (src/ui.c) drawn by CUI's software renderer,
 * the same path the overlay uses, and checked pixel by pixel, with the
 * product's own embedded resources (Vazirmatn, the Hugeicons subset).
 *
 * Usage: test_ui <resources dir> [output directory for preview PNGs]
 */
#include "ls_ui.h"
#include "ls_test.h"

#include <cui/cui_render.h>

#include <math.h>
#include <stdlib.h>

typedef struct harness {
    cui_ctx *ui;
    cui_sw_renderer *sw;
    cui_font fonts[LS_TYPE_COUNT];
    cui_font icons;
    float cap_ratio;
    unsigned char *px;
    int w, h;
    float scale;
    ls_frame_result last;
    ls_geometry geo;
    float cw, ch;
    ls_island island;
    ls_pointer ptr;          /* the host-polled pointer the island acts on */
} harness;

static const char *g_res;
static const char *g_out_dir;
static const char *FONT_FILES[LS_TYPE_COUNT] = { "Vazirmatn-Regular.ttf", "Vazirmatn-Medium.ttf", "Vazirmatn-SemiBold.ttf", "Vazirmatn-Bold.ttf" };

static void *read_all(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *d = len > 0 ? malloc((size_t)len) : NULL;
    if (d && fread(d, 1, (size_t)len, f) != (size_t)len) { free(d); d = NULL; }
    fclose(f);
    *n = d ? (size_t)len : 0;
    return d;
}

static ls_palette palette_dark(ls_rgb accent) {
    ls_palette p;
    memset(&p, 0, sizeof p);
    p.accent = accent;
    p.accent_text = ls_text_on(accent);
    p.surface = (ls_rgb){ 32, 32, 32 };
    p.surface_alpha = 255;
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
    char path[1024];
    for (int i = 0; i < LS_TYPE_COUNT; i++) {
        snprintf(path, sizeof path, "%s/%s", g_res, FONT_FILES[i]);
        size_t n;
        void *d = read_all(path, &n);
        if (!d) return false;
        if (i == LS_TYPE_LABEL) h->cap_ratio = ls_font_cap_ratio(d, n);
        h->fonts[i] = cui_font_load_memory(h->ui, d, n, true);
        free(d);
        if (h->fonts[i] < 0) return false;
    }
    snprintf(path, sizeof path, "%s/hugeicons-csl.ttf", g_res);
    h->icons = cui_font_load_file(h->ui, path);
    if (h->icons < 0) return false;
    cui_font_set_role(h->ui, CUI_FONT_BODY, h->fonts[LS_TYPE_BODY]);
    cui_font_set_role(h->ui, CUI_FONT_MEDIUM, h->fonts[LS_TYPE_CONTROL]);
    cui_font_set_role(h->ui, CUI_FONT_ICONS, h->icons);
    h->scale = scale;
    h->ptr.valid = true;
    h->ptr.x = h->ptr.y = -1000;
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
    v->font = h->fonts[LS_TYPE_LABEL];
    memcpy(v->fonts, h->fonts, sizeof h->fonts);
    v->cap_ratio = h->cap_ratio;
    v->pointer = h->ptr;
    ls_ui_apply_settings(h->ui, &v->palette);
    ls_ui_measure(h->ui, v, &h->geo);
    ls_ui_canvas_size(h->ui, v, &h->cw, &h->ch);
    cui_set_viewport(h->ui, h->cw, h->ch, h->scale);
    cui_begin_frame(h->ui, dt);
    h->last = ls_ui_frame(h->ui, v, &h->island, true);
    cui_end_frame(h->ui);
    v->open_request = false;
    const cui_draw_data *dd = cui_get_draw_data(h->ui);
    if (dd->width_px != h->w || dd->height_px != h->h) {
        free(h->px);
        h->w = dd->width_px; h->h = dd->height_px;
        h->px = calloc((size_t)h->w * (size_t)h->h, 4);
    }
    cui_sw_render(h->sw, dd, h->px, h->w, h->h, h->w * 4, CUI_SW_RGBA);
}

static void h_frames(harness *h, ls_view *v, float seconds) {
    int n = (int)(seconds * 60.0f + 0.5f);
    for (int i = 0; i < n; i++) h_frame(h, v, 1.0f / 60.0f);
}

static void h_settle(harness *h, ls_view *v) { h_frames(h, v, 2.0f); }

/* Runs frames until nothing moves and no timer is pending (max 6 s). Returns seconds. */
static float h_run_until_idle(harness *h, ls_view *v) {
    float t = 0;
    for (int i = 0; i < 360; i++) {
        h_frame(h, v, 1.0f / 60.0f);
        t += 1.0f / 60.0f;
        if (!cui_needs_redraw(h->ui) && h->last.wake_after < 0) break;
    }
    return t;
}

/* The pointer, as the host polls it, and CUI's own (delivered only while interactive). */
static void h_point(harness *h, float x, float y) {
    h->ptr.x = x; h->ptr.y = y;
    cui_input_mouse_move(h->ui, x, y);
}
static void h_away(harness *h) {
    h->ptr.x = h->ptr.y = -1000;
    cui_input_mouse_leave(h->ui);
}
static void h_button(harness *h, cui_mouse_button b, bool down) {
    h->ptr.buttons = down;
    cui_input_mouse_button(h->ui, b, down);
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

/* Open segment i in canvas coordinates (DIP). */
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

static int h_outside_pixels(harness *h) {
    int n = 0;
    for (int y = 0; y < h->h; y++)
        for (int x = 0; x < h->w; x++)
            if (h->px[((size_t)y * h->w + x) * 4 + 3] > 8 && !h_in_shape(h, x, y, 2.0f * h->scale)) n++;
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

/* Ink of color `c` inside a DIP rectangle: bounding box in px and count. */
typedef struct ink { int n; float x0, y0, x1, y1; } ink;
static ink h_ink(harness *h, ls_rectf r, ls_rgb c, int tol) {
    ink k = { 0, 1e9f, 1e9f, -1e9f, -1e9f };
    int x0 = (int)(r.x * h->scale), y0 = (int)(r.y * h->scale), x1 = (int)((r.x + r.w) * h->scale), y1 = (int)((r.y + r.h) * h->scale);
    for (int y = y0; y < y1 && y < h->h; y++)
        for (int x = x0; x < x1 && x < h->w; x++) {
            if (x < 0 || y < 0) continue;
            const unsigned char *p = h->px + ((size_t)y * h->w + x) * 4;
            if (p[3] > 200 && near_rgb(p, c, tol)) {
                k.n++;
                if (x < k.x0) k.x0 = (float)x;
                if (y < k.y0) k.y0 = (float)y;
                if (x > k.x1) k.x1 = (float)x;
                if (y > k.y1) k.y1 = (float)y;
            }
        }
    return k;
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
    v.show_settings = true;
    return v;
}

/* the middle of the idle island */
static void h_hover_island(harness *h) { h_point(h, h->cw * 0.5f, 10); }

/* Delayed Hover: dwell, then open. */
static void h_expand(harness *h, ls_view *v) {
    h_settle(h, v);
    h_hover_island(h);
    h_frames(h, v, 1.5f);
}

static const ls_rgb ACCENT_BLUE = { 0, 120, 212 };
static const ls_rgb ACCENT_LIGHT = { 153, 235, 255 };
static const ls_rgb ACCENT_GREEN = { 16, 124, 16 };

/* ---------------- idle island ---------------- */

TEST(idle_island_at_every_dpi) {
    float scales[] = { 1.0f, 1.25f, 1.5f, 1.75f, 2.0f };
    for (int i = 0; i < 5; i++) {
        harness h;
        CHECK(h_init(&h, scales[i]));
        ls_view v = view2(0, palette_dark(ACCENT_BLUE));
        h_settle(&h, &v);
        CHECK(h.last.state == LS_ISLAND_IDLE);
        CHECK(!h.last.interactive);                                     /* click-through */
        CHECK_NEAR(h.last.island.w, 68, 0.01);
        CHECK_NEAR(h.last.island.h, 26, 0.01);
        CHECK_NEAR(h.last.island.y, 0, 0.001);                         /* attached to the top */
        CHECK_NEAR(h.last.island.x + h.last.island.w / 2, h.cw / 2, 0.01);  /* centered */
        CHECK_NEAR(h.last.idle.w, 68, 0.01);
        /* top edge is solid (no gap to the screen edge), lower corners transparent */
        CHECK(h_px(&h, h.cw / 2, 0.2f)[3] > 0);
        CHECK(h_px(&h, h.last.island.x + 0.6f, 25.4f)[3] == 0);
        CHECK(h_px(&h, h.last.island.x + 67.4f, 25.4f)[3] == 0);
        CHECK(h_outside_pixels(&h) == 0);
        CHECK(h_premul_violations(&h) == 0);
        if (i == 0) h_png(&h, "island-idle-en");
        if (i == 4) h_png(&h, "island-idle-en-200pct");
        h_free(&h);
    }
}

TEST(idle_shows_only_the_active_language_centered) {
    float dpis[] = { 1.0f, 1.5f, 2.0f };
    for (int d = 0; d < 3; d++) {
        harness h;
        CHECK(h_init(&h, dpis[d]));
        ls_view v = view2(1, palette_dark(ACCENT_BLUE));
        h_settle(&h, &v);
        float cx = h.cw / 2;
        CHECK(near_rgb(h_px(&h, cx - 26, 13), ACCENT_BLUE, 3));
        /* inactive segments are hidden: where EN sits when open, nothing is drawn */
        ls_rectf en = h_seg(&h, 0);
        CHECK(h_px(&h, en.x + 6, en.y + en.h / 2)[3] == 0);
        /* the label is optically centered in the pill: ink box center within 1 px */
        ls_rectf pill = { h.last.idle.x + 3, 3, h.last.idle.w - 6, h.last.idle.h - 6 };
        ink k = h_ink(&h, pill, v.palette.accent_text, 60);
        CHECK(k.n > 10);
        float icx = (k.x0 + k.x1 + 1) * 0.5f / h.scale, icy = (k.y0 + k.y1 + 1) * 0.5f / h.scale;
        printf("    %.0f%%: label ink center off by %.2f, %.2f DIP\n", dpis[d] * 100, icx - (pill.x + pill.w / 2), icy - (pill.y + pill.h / 2));
        CHECK(fabsf(icx - (pill.x + pill.w / 2)) <= 1.0f / h.scale + 0.5f);
        CHECK(fabsf(icy - (pill.y + pill.h / 2)) <= 1.0f / h.scale + 0.5f);
        CHECK(ls_contrast(v.palette.accent_text, ACCENT_BLUE) >= 4.5f);
        if (d == 0) h_png(&h, "island-idle-fa");
        h_free(&h);
    }
}

TEST(idle_is_translucent_open_is_nearly_opaque) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_settle(&h, &v);
    /* the surface beside the pill: 65% */
    const unsigned char *idle = h_px(&h, h.last.island.x + 1.2f, 1);
    printf("    surface alpha idle %d\n", idle[3]);
    CHECK(abs(idle[3] - (int)(0.65f * 255)) <= 8);
    h_hover_island(&h);
    h_frames(&h, &v, 1.5f);
    const unsigned char *open = h_px(&h, h.last.island.x + 2, 1);
    printf("    surface alpha open %d\n", open[3]);
    CHECK(abs(open[3] - (int)(0.97f * 255)) <= 8);
    /* custom opacities apply, labels stay solid */
    v.idle_opacity = 0.35f;
    h_away(&h);
    h_run_until_idle(&h, &v);
    CHECK(abs(h_px(&h, h.last.island.x + 1.2f, 1)[3] - (int)(0.35f * 255)) <= 8);
    ls_rectf pill = { h.last.idle.x + 3, 3, h.last.idle.w - 6, h.last.idle.h - 6 };
    CHECK(h_ink(&h, pill, v.palette.accent_text, 60).n > 10);
    h_free(&h);
}

/* ---------------- intentional activation ---------------- */

TEST(quick_pass_does_not_open) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_settle(&h, &v);
    h_hover_island(&h);
    bool interactive = false, pending = false;
    for (int i = 0; i < 15; i++) {                           /* 250 ms over the island */
        h_frame(&h, &v, 1.0f / 60.0f);
        interactive |= h.last.interactive;
        pending |= h.last.state == LS_ISLAND_HOVER_PENDING;
    }
    h_away(&h);
    h_run_until_idle(&h, &v);
    CHECK(pending);
    CHECK(!interactive);
    CHECK(h.last.progress < 0.001f);
    CHECK(h.last.state == LS_ISLAND_IDLE);
    /* the dwell does not add up across visits */
    h_hover_island(&h);
    h_frames(&h, &v, 0.3f);
    CHECK(h.last.progress < 0.001f && !h.last.interactive);
    h_free(&h);
}

TEST(deliberate_dwell_opens_and_takes_input) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_settle(&h, &v);
    CHECK(!cui_needs_redraw(h.ui));
    h_hover_island(&h);
    float t = 0, t_open = -1, t95 = -1;
    int bad = 0;
    for (int i = 0; i < 120; i++) {
        h_frame(&h, &v, 1.0f / 60.0f);
        t += 1.0f / 60.0f;
        if (t_open < 0 && h.last.interactive) t_open = t;
        if (t95 < 0 && h.last.progress >= 0.95f) t95 = t;
        /* width grows from the center, height from the top, shapes agree every frame */
        if (fabsf(h.last.island.x + h.last.island.w / 2 - h.cw / 2) > 0.01f || h.last.island.y != 0.0f) { bad++; printf("    frame %d: off center\n", i); }
        if (h_outside_pixels(&h) != 0) { bad++; printf("    frame %d: %d px outside\n", i, h_outside_pixels(&h)); }
        if (t_open > 0 && h.last.progress > 0.3f && h.last.progress < 0.7f) h_png(&h, "island-expanding");
        if (t95 > 0 && !cui_needs_redraw(h.ui) && h.last.wake_after < 0) break;
    }
    printf("    opens (interactive) after %.0f ms, 95%% expanded after %.0f ms\n", t_open * 1000, t95 * 1000);
    CHECK(bad == 0);
    CHECK(t_open >= 0.44f && t_open <= 0.50f);              /* 450 ms dwell */
    CHECK(t95 - t_open >= 0.08f && t95 - t_open <= 0.30f);  /* ~180 ms animation */
    CHECK(h.last.state == LS_ISLAND_INTERACTIVE);
    CHECK(h.last.interactive);
    CHECK_NEAR(h.last.island.w, 208, 0.05);                 /* two layouts and the settings button */
    CHECK_NEAR(h.last.island.h, 46, 0.05);
    CHECK_NEAR(h.last.island_radius, 23, 0.05);
    CHECK(!cui_needs_redraw(h.ui));
    h_png(&h, "island-expanded-en");
    h_free(&h);
}

TEST(press_during_dwell_cancels_until_a_fresh_visit) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_settle(&h, &v);
    h_hover_island(&h);
    h_frames(&h, &v, 0.2f);
    h_button(&h, CUI_MOUSE_LEFT, true);                      /* a click on the tab underneath */
    h_frames(&h, &v, 0.1f);
    CHECK(!h.last.interactive);
    h_button(&h, CUI_MOUSE_LEFT, false);
    h_frames(&h, &v, 1.0f);                                  /* staying put: still cancelled */
    CHECK(!h.last.interactive && h.last.progress < 0.001f);
    h_away(&h);
    h_frames(&h, &v, 0.1f);
    h_hover_island(&h);                                      /* a fresh visit opens again */
    h_frames(&h, &v, 0.8f);
    CHECK(h.last.interactive);
    h_free(&h);
}

TEST(drag_across_the_island_never_activates) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_settle(&h, &v);
    h_button(&h, CUI_MOUSE_LEFT, true);                      /* dragging a tab or a window */
    bool interactive = false;
    for (int i = 0; i < 90; i++) {
        h_point(&h, h.cw * 0.5f - 30 + (float)(i % 30) * 2, 10);
        h_frame(&h, &v, 1.0f / 60.0f);
        interactive |= h.last.interactive;
    }
    h_button(&h, CUI_MOUSE_LEFT, false);                     /* drop on the island */
    h_frames(&h, &v, 1.0f);
    interactive |= h.last.interactive;
    CHECK(!interactive);
    CHECK(h.last.progress < 0.001f);
    /* without drag protection, a held button still never activates; release starts a fresh interval */
    h_away(&h);
    h_frames(&h, &v, 0.1f);
    h_hover_island(&h);
    v.interaction_set = true;
    ls_interaction_defaults(&v.interaction);
    v.interaction.drag_protection = false;
    h_button(&h, CUI_MOUSE_LEFT, true);
    h_frames(&h, &v, 1.0f);
    CHECK(!h.last.interactive);
    h_button(&h, CUI_MOUSE_LEFT, false);
    h_frames(&h, &v, 0.3f);
    CHECK(!h.last.interactive);
    h_frames(&h, &v, 0.5f);
    CHECK(h.last.interactive);
    h_free(&h);
}

TEST(activation_methods) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    v.interaction_set = true;
    ls_interaction_defaults(&v.interaction);
    /* Instant Hover */
    v.interaction.method = LS_ACTIVATE_INSTANT;
    h_settle(&h, &v);
    h_hover_island(&h);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.interactive);
    h_away(&h); h_run_until_idle(&h, &v);
    CHECK(!h.last.interactive && h.last.progress < 0.001f);
    /* Alt + Hover */
    v.interaction.method = LS_ACTIVATE_ALT;
    h_hover_island(&h);
    h_frames(&h, &v, 1.0f);
    CHECK(!h.last.interactive);
    h.ptr.alt = true;
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.interactive);
    h.ptr.alt = false;
    h_away(&h); h_run_until_idle(&h, &v);
    /* Keyboard Shortcut Only */
    v.interaction.method = LS_ACTIVATE_SHORTCUT;
    h_hover_island(&h);
    h_frames(&h, &v, 1.5f);
    CHECK(!h.last.interactive && h.last.progress < 0.001f);
    h_away(&h);
    h_frames(&h, &v, 0.1f);
    v.open_request = true;                                   /* the shortcut */
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.interactive);
    h_frames(&h, &v, 1.0f);
    CHECK(h.last.interactive);                               /* waits for the pointer */
    h_hover_island(&h);
    h_frames(&h, &v, 0.5f);
    h_away(&h);
    h_run_until_idle(&h, &v);
    CHECK(!h.last.interactive && h.last.progress < 0.001f);  /* pointed at, then left: closes */
    v.open_request = true;                                   /* opened and never pointed at: closes by itself */
    h_frame(&h, &v, 1.0f / 60.0f);
    h_frames(&h, &v, LS_SHORTCUT_GRACE + 1.0f);
    CHECK(!h.last.interactive && h.last.progress < 0.001f);
    h_free(&h);
}

TEST(leave_collapses_after_delay_and_releases_input_at_once) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_expand(&h, &v);
    CHECK(h.last.state == LS_ISLAND_INTERACTIVE);
    h_away(&h);
    h_frames(&h, &v, 0.15f);
    CHECK(h.last.progress > 0.99f);                         /* still open: the delay protects it */
    CHECK(h.last.state == LS_ISLAND_COLLAPSE_PENDING);
    CHECK(!h.last.interactive);                             /* but no longer takes input */
    float rest = h_run_until_idle(&h, &v);
    printf("    collapsed %.0f ms after leaving\n", (0.15f + rest) * 1000);
    CHECK(h.last.state == LS_ISLAND_IDLE);
    CHECK_NEAR(h.last.island.w, 68, 0.05);
    CHECK(!cui_needs_redraw(h.ui));
    CHECK(cui_next_wakeup(h.ui) < 0);                       /* back to sleeping */
    h_free(&h);
}

TEST(own_click_keeps_ownership_until_release) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_expand(&h, &v);
    ls_rectf s1 = h_seg(&h, 1);
    h_point(&h, s1.x + 20, s1.y + s1.h / 2);
    h_frame(&h, &v, 1.0f / 60.0f);
    h_button(&h, CUI_MOUSE_LEFT, true);
    h_frame(&h, &v, 1.0f / 60.0f);
    h_point(&h, s1.x + 20, 200);                             /* pressed, then dragged away */
    h_frames(&h, &v, 1.0f);
    CHECK(h.last.interactive);                               /* ownership kept mid-gesture */
    CHECK(h.last.progress > 0.99f);
    h_button(&h, CUI_MOUSE_LEFT, false);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.clicked == -1);                             /* released elsewhere: no action */
    h_run_until_idle(&h, &v);
    CHECK(!h.last.interactive);
    h_free(&h);
}

TEST(reentry_during_collapse_reverses_smoothly) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_expand(&h, &v);
    h_away(&h);
    h_frames(&h, &v, 0.33f);                                 /* past the delay, collapsing */
    CHECK(h.last.state == LS_ISLAND_COLLAPSING);
    float p0 = h.last.progress;
    CHECK(p0 < 0.99f && p0 > 0.05f);
    h_hover_island(&h);                                      /* back while it closes: a fresh dwell */
    h_frames(&h, &v, 0.1f);
    float prev = h.last.progress, max_jump = 0;
    for (int i = 0; i < 70; i++) {
        h_frame(&h, &v, 1.0f / 60.0f);
        float d = h.last.progress - prev;
        if (fabsf(d) > max_jump) max_jump = fabsf(d);
        prev = h.last.progress;
    }
    CHECK(max_jump < 0.25f);                                 /* no snaps */
    CHECK(h.last.state == LS_ISLAND_INTERACTIVE);
    /* rapid in/out flicker never leaves stray pixels or a stuck state */
    for (int k = 0; k < 8; k++) {
        if (k % 2) h_hover_island(&h); else h_away(&h);
        for (int i = 0; i < 5; i++) { h_frame(&h, &v, 1.0f / 60.0f); CHECK(h_outside_pixels(&h) == 0); }
    }
    h_away(&h);
    h_run_until_idle(&h, &v);
    CHECK(h.last.state == LS_ISLAND_IDLE && !h.last.interactive);
    h_free(&h);
}

TEST(layout_change_does_not_open) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_settle(&h, &v);
    v.active = 1;
    h_run_until_idle(&h, &v);
    CHECK(h.last.progress < 0.001f && !h.last.interactive);
    ls_rectf pill = { h.last.idle.x + 3, 3, h.last.idle.w - 6, h.last.idle.h - 6 };
    CHECK(h_ink(&h, pill, v.palette.accent_text, 60).n > 10);
    h_free(&h);
}

/* ---------------- open island ---------------- */

TEST(active_segment_uses_accent_and_labels_are_centered) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(1, palette_dark(ACCENT_BLUE));
    h_expand(&h, &v);
    ls_rectf a = h_seg(&h, 1), b = h_seg(&h, 0);
    CHECK(near_rgb(h_px(&h, a.x + 8, a.y + a.h / 2), ACCENT_BLUE, 3));
    CHECK(!near_rgb(h_px(&h, b.x + 8, b.y + b.h / 2), ACCENT_BLUE, 40));
    ink ka = h_ink(&h, a, v.palette.accent_text, 60), kb = h_ink(&h, b, v.palette.text, 60);
    CHECK(ka.n > 10 && kb.n > 10);
    float acy = (ka.y0 + ka.y1 + 1) * 0.5f, bcy = (kb.y0 + kb.y1 + 1) * 0.5f;
    printf("    FA ink center %.2f, EN ink center %.2f, segment center %.2f px\n", acy, bcy, (a.y + a.h / 2) * h.scale);
    CHECK(fabsf(acy - (a.y + a.h / 2) * h.scale) <= 1.0f);
    CHECK(fabsf(bcy - (b.y + b.h / 2) * h.scale) <= 1.0f);
    CHECK(fabsf(((ka.x0 + ka.x1 + 1) * 0.5f) - (a.x + a.w / 2) * h.scale) <= 1.0f);
    h_png(&h, "island-expanded-fa");
    h_free(&h);
}

TEST(settings_button_is_a_hugeicon_and_reports_clicks) {
    harness h;
    CHECK(h_init(&h, 1.25f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_expand(&h, &v);
    CHECK(h.geo.has_action);
    ls_rectf ar = h.geo.action;
    ar.x += (h.cw - h.geo.width) * 0.5f;
    ink k = h_ink(&h, ar, v.palette.text, 90);
    printf("    settings icon: %d px of ink\n", k.n);
    CHECK(k.n > 20);                                          /* the glyph is drawn (icon font loaded) */
    float icx = (k.x0 + k.x1 + 1) * 0.5f / h.scale, icy = (k.y0 + k.y1 + 1) * 0.5f / h.scale;
    CHECK(fabsf(icx - (ar.x + ar.w / 2)) <= 1.0f && fabsf(icy - (ar.y + ar.h / 2)) <= 1.0f);
    h_point(&h, ar.x + ar.w / 2, ar.y + ar.h / 2);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.hovered == -1);
    h_button(&h, CUI_MOUSE_LEFT, true);
    h_frame(&h, &v, 1.0f / 60.0f);
    h_button(&h, CUI_MOUSE_LEFT, false);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.settings && h.last.clicked == -1);
    h_png(&h, "island-settings-hover");
    h_free(&h);
}

TEST(clicks_and_right_clicks_report_segments) {
    harness h;
    CHECK(h_init(&h, 1.5f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_expand(&h, &v);
    ls_rectf s1 = h_seg(&h, 1);
    h_point(&h, s1.x + 20, s1.y + s1.h / 2);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.hovered == 1);
    h_button(&h, CUI_MOUSE_LEFT, true);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.clicked == -1);
    h_button(&h, CUI_MOUSE_LEFT, false);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.clicked == 1);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.clicked == -1);
    h_button(&h, CUI_MOUSE_RIGHT, true);
    h_frame(&h, &v, 1.0f / 60.0f);
    h_button(&h, CUI_MOUSE_RIGHT, false);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.right_clicked == 1);
    CHECK(h.last.clicked == -1);
    h_free(&h);
}

TEST(idle_island_ignores_clicks) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_settle(&h, &v);
    h_hover_island(&h);
    h_button(&h, CUI_MOUSE_LEFT, true);
    h_frame(&h, &v, 1.0f / 60.0f);
    h_button(&h, CUI_MOUSE_LEFT, false);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(h.last.clicked == -1 && !h.last.settings && !h.last.interactive);
    h_free(&h);
}

TEST(accent_change_repaints) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_settle(&h, &v);
    float cx = h.cw / 2;
    CHECK(near_rgb(h_px(&h, cx - 26, 13), ACCENT_BLUE, 3));
    v.palette = palette_dark(ACCENT_GREEN);
    h_frame(&h, &v, 1.0f / 60.0f);
    CHECK(near_rgb(h_px(&h, cx - 26, 13), ACCENT_GREEN, 3));
    h_png(&h, "island-idle-green-accent");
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
    ls_rectf pill = { h.last.idle.x + 3, 3, h.last.idle.w - 6, h.last.idle.h - 6 };
    CHECK(h_ink(&h, pill, (ls_rgb){ 0, 0, 0 }, 60).n > 10);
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
    CHECK(!cui_needs_redraw(h.ui));     /* open and still: also idle */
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
    h_frames(&h, &v, 0.5f);
    CHECK(h.last.progress > 0.999f);
    v.active = 1;
    h_frame(&h, &v, 1.0f / 60.0f);
    ls_rectf a = h_seg(&h, 1);
    CHECK(near_rgb(h_px(&h, a.x + 8, a.y + a.h / 2), ACCENT_BLUE, 3));
    CHECK(!cui_needs_redraw(h.ui));
    h_away(&h);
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
    CHECK(h_px(&h, h.cw / 2, 13)[3] > 0);   /* still a visible island */
    h_free(&h);
}

TEST(dynamic_width_three_and_four_languages) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(2, palette_dark(ACCENT_BLUE));
    v.count = 3; v.labels[2] = "DE";
    h_expand(&h, &v);
    CHECK_NEAR(h.last.island.w, 7 + 3 * 77 + 3 * 4 + 32 + 7, 0.05);
    CHECK(h_outside_pixels(&h) == 0);
    h_png(&h, "island-three-expanded-de");
    v.count = 4; v.labels[3] = "FR";
    h_settle(&h, &v);
    CHECK_NEAR(h.last.island.w, 7 + 4 * 77 + 4 * 4 + 32 + 7, 0.05);
    CHECK_NEAR(h.last.island.x + h.last.island.w / 2, h.cw / 2, 0.01);
    v.count = 3; v.labels[0] = "EN-US"; v.labels[1] = "EN-GB"; v.labels[2] = "FA"; v.active = 0;
    h_settle(&h, &v);
    CHECK(h.geo.segment_width >= 77);
    h_png(&h, "island-duplicate-languages");
    h_away(&h);
    h_run_until_idle(&h, &v);
    CHECK(h.last.island.w >= 68);              /* idle pill fits "EN-US" */
    h_png(&h, "island-idle-en-us");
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
    CHECK(h_px(&h, h.last.island.x + 1.5f, 1)[3] == 255);   /* idle: opaque too */
    h_expand(&h, &v);
    ls_rectf s = h_seg(&h, 1);
    CHECK(h_px(&h, s.x + 6, 3)[3] == 255);
    h_png(&h, "island-high-contrast");
    h_free(&h);
}

TEST(interface_scale_and_alignment) {
    float ks[] = { 0.75f, 1.0f, 1.5f };
    const char *names[] = { "island-scale-75", "island-scale-100", "island-scale-150" };
    for (int i = 0; i < 3; i++) {
        harness h;
        CHECK(h_init(&h, 1.0f));
        ls_view v = view2(0, palette_dark(ACCENT_BLUE));
        v.scale = ks[i];
        h_settle(&h, &v);
        CHECK_NEAR(h.last.island.h, 26 * ks[i], 0.05);
        CHECK(h.last.island.w >= 68 * ks[i] - 0.05f);
        ls_rectf pill = { h.last.idle.x + 3 * ks[i], 3 * ks[i], h.last.idle.w - 6 * ks[i], h.last.idle.h - 6 * ks[i] };
        ink k = h_ink(&h, pill, v.palette.accent_text, 60);
        CHECK(k.n > 5);
        CHECK(fabsf((k.y0 + k.y1 + 1) * 0.5f - (pill.y + pill.h / 2)) <= 1.0f);
        h_png(&h, names[i]);
        h_expand(&h, &v);
        CHECK_NEAR(h.last.island.h, 46 * ks[i], 0.05);
        CHECK_NEAR(h.last.island.w, 208 * ks[i], 0.6);
        CHECK(h_outside_pixels(&h) == 0);
        char nm[64];
        snprintf(nm, sizeof nm, "%s-expanded", names[i]);
        h_png(&h, nm);
        h_free(&h);
    }
    /* left / right anchoring */
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    v.align = -1;
    h_settle(&h, &v);
    CHECK_NEAR(h.last.island.x, 0, 0.01);
    h_point(&h, 20, 10);
    h_frames(&h, &v, 1.2f);
    CHECK(h.last.interactive);
    CHECK_NEAR(h.last.island.x, 0, 0.01);
    v.align = 1;
    h_away(&h);
    h_run_until_idle(&h, &v);
    CHECK_NEAR(h.last.island.x + h.last.island.w, h.cw, 0.01);
    h_free(&h);
}

/* ---------------- correction surfaces ---------------- */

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
    CHECK(h.last.state == LS_ISLAND_SUGGESTION);
    CHECK(h.last.interactive);                               /* its own region takes input */
    CHECK(h.last.island.w >= LS_NOTICE_MIN_WIDTH_DIP - 0.5f && h.last.island.w <= LS_NOTICE_MAX_WIDTH_DIP + 0.5f);
    CHECK(h.last.island.h > LS_HEIGHT_DIP);
    CHECK(!cui_needs_redraw(h.ui));                    /* settled: no continuous rendering */
    /* the Persian preview is right-aligned (RTL inside the LTR surface) */
    float nx = h.last.island.x;
    ink k = h_ink(&h, (ls_rectf){ nx, 54, h.last.island.w, 24 }, s.palette.text, 60);
    CHECK(k.n > 30);
    CHECK(k.x1 / h.scale > nx + h.last.island.w - LS_NOTICE_PAD_DIP - 3);
    h_png(&h, "island-suggestion-aggregated");
    h_away(&h);
    h_run_until_idle(&h, &s);
    CHECK(h.last.state == LS_ISLAND_SUGGESTION);       /* leaving does not close a pending suggestion */
    h_free(&h);
}

TEST(suggestion_buttons) {
    harness h;
    CHECK(h_init(&h, 1.25f));
    ls_view s = view_suggestion("sghl lk", "سلام من");
    h_settle(&h, &s);
    float nx = h.last.island.x, nr = nx + h.last.island.w, by = h.last.island.h - 12 - 14;
    ink acc = h_ink(&h, (ls_rectf){ nr - 90, by - 12, 80, 24 }, ACCENT_BLUE, 30);
    CHECK(acc.n > 100);                                       /* Apply is the accent */
    h_png(&h, "island-suggestion-fa");
    h_point(&h, nr - LS_NOTICE_PAD_DIP - 20, by);
    h_frame(&h, &s, 1.0f / 60.0f);
    h_button(&h, CUI_MOUSE_LEFT, true);
    h_frame(&h, &s, 1.0f / 60.0f);
    h_button(&h, CUI_MOUSE_LEFT, false);
    h_frame(&h, &s, 1.0f / 60.0f);
    CHECK(h.last.apply && !h.last.dismiss);
    h_frame(&h, &s, 1.0f / 60.0f);
    CHECK(!h.last.apply);
    h_point(&h, nr - 137, by);                                /* Dismiss, left of Apply */
    h_frame(&h, &s, 1.0f / 60.0f);
    h_button(&h, CUI_MOUSE_LEFT, true);
    h_frame(&h, &s, 1.0f / 60.0f);
    h_button(&h, CUI_MOUSE_LEFT, false);
    h_frame(&h, &s, 1.0f / 60.0f);
    CHECK(h.last.dismiss && !h.last.apply);
    ls_view v = view2(0, palette_dark(ACCENT_BLUE));
    h_away(&h);
    h_run_until_idle(&h, &v);
    CHECK(h.last.notice_progress < 0.001f);
    CHECK(h.last.state == LS_ISLAND_IDLE);
    CHECK_NEAR(h.last.island.w, 68, 0.05);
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

TEST(feedback_is_brief_and_click_through) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    ls_view v = view2(1, palette_dark(ACCENT_BLUE));
    v.notice.kind = LS_NOTICE_RESULT;
    v.notice.message = "Corrected to FA";
    v.notice.success = true;
    v.notice.icon = LS_FEEDBACK_CHECK;
    h_settle(&h, &v);
    CHECK(h.last.state == LS_ISLAND_FEEDBACK);
    CHECK(!h.last.interactive);
    CHECK(h.last.island.h < LS_HEIGHT_DIP);
    CHECK(h_outside_pixels(&h) == 0);
    int blue = 0;                                             /* the check icon, in the accent */
    for (float y = 4; y < 30; y += 0.5f)
        for (float x = h.last.island.x + 10; x < h.last.island.x + 32; x += 0.5f) {
            const unsigned char *q = h_px(&h, x, y);
            if (q[3] > 60 && q[2] > q[0] + 60) blue++;
        }
    CHECK(blue > 8);
    h_png(&h, "island-feedback");
    v.notice.message = "Undone";
    v.notice.icon = LS_FEEDBACK_UNDO;
    h_settle(&h, &v);
    h_png(&h, "island-feedback-undo");
    h_free(&h);
}

/* ---------------- typography ---------------- */

TEST(vazirmatn_weights_and_persian_shaping) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    CHECK(h.cap_ratio > 0.6f && h.cap_ratio < 0.8f);
    const char *s = "Correction suggestion";
    float w[LS_TYPE_COUNT];
    for (int i = 0; i < LS_TYPE_COUNT; i++) w[i] = cui_measure_text(h.ui, h.fonts[i], 14, s, (int)strlen(s)).width;
    printf("    widths Regular %.1f Medium %.1f SemiBold %.1f Bold %.1f\n", w[0], w[1], w[2], w[3]);
    CHECK(w[0] < w[1] && w[1] < w[2] && w[2] < w[3]);          /* four real weights */
    cui_font fa = h.fonts[LS_TYPE_CONTROL];
    const char *word = "سلام";
    float joined = cui_measure_text(h.ui, fa, 15, word, (int)strlen(word)).width;
    float isolated = 0;
    const char *letters[] = { "س", "ل", "ا", "م" };
    for (int i = 0; i < 4; i++) isolated += cui_measure_text(h.ui, fa, 15, letters[i], (int)strlen(letters[i])).width;
    printf("    \"سلام\" shaped %.1f DIP, isolated letters %.1f DIP\n", joined, isolated);
    CHECK(joined > 0 && joined < isolated * 0.95f);
    float zw = cui_measure_text(h.ui, fa, 15, "می\xE2\x80\x8Cنویسم", (int)strlen("می\xE2\x80\x8Cنویسم")).width;
    float nz = cui_measure_text(h.ui, fa, 15, "مینویسم", (int)strlen("مینویسم")).width;
    CHECK(zw > nz);                                            /* ZWNJ breaks the join */
    float mixed = cui_measure_text(h.ui, fa, 15, "سلام API", (int)strlen("سلام API")).width;
    CHECK(mixed > joined);
    h_free(&h);
}

TEST(hugeicons_resource_has_every_role) {
    harness h;
    CHECK(h_init(&h, 1.0f));
    const char *icons[] = { LS_ICON_SETTINGS, LS_ICON_GENERAL, LS_ICON_APPEARANCE, LS_ICON_BEHAVIOR, LS_ICON_CORRECTION,
                            LS_ICON_SHORTCUTS, LS_ICON_APPLICATIONS, LS_ICON_INFO, LS_ICON_CHECK, LS_ICON_CLOSE, LS_ICON_UNDO,
                            LS_ICON_RESET, LS_ICON_VISIBILITY, LS_ICON_HIDDEN, LS_ICON_STARTUP, LS_ICON_WARNING, LS_ICON_CHEVRON_DOWN,
                            LS_ICON_CHEVRON_RIGHT, LS_ICON_SEARCH, LS_ICON_ADD, LS_ICON_REMOVE, LS_ICON_EXTERNAL_LINK, LS_ICON_MAGIC,
                            LS_ICON_TRANSLATE, LS_ICON_PAUSE };
    { volatile int n_icons = (int)(sizeof icons / sizeof icons[0]); CHECK(n_icons == LS_ICON_COUNT); }
    for (int i = 0; i < LS_ICON_COUNT; i++) {
        cui_text_metrics m = cui_measure_text(h.ui, h.icons, 20, icons[i], (int)strlen(icons[i]));
        CHECK_NEAR(m.width, 20, 0.5);                           /* every glyph present, one em wide */
    }
    h_free(&h);
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: test_ui <resources dir> [png dir]\n"); return 2; }
    g_res = argv[1];
    g_out_dir = argc > 2 ? argv[2] : NULL;
    RUN(idle_island_at_every_dpi);
    RUN(idle_shows_only_the_active_language_centered);
    RUN(idle_is_translucent_open_is_nearly_opaque);
    RUN(quick_pass_does_not_open);
    RUN(deliberate_dwell_opens_and_takes_input);
    RUN(press_during_dwell_cancels_until_a_fresh_visit);
    RUN(drag_across_the_island_never_activates);
    RUN(activation_methods);
    RUN(leave_collapses_after_delay_and_releases_input_at_once);
    RUN(own_click_keeps_ownership_until_release);
    RUN(reentry_during_collapse_reverses_smoothly);
    RUN(layout_change_does_not_open);
    RUN(active_segment_uses_accent_and_labels_are_centered);
    RUN(settings_button_is_a_hugeicon_and_reports_clicks);
    RUN(clicks_and_right_clicks_report_segments);
    RUN(idle_island_ignores_clicks);
    RUN(accent_change_repaints);
    RUN(light_and_dark_surfaces);
    RUN(accent_text_contrast);
    RUN(no_rendering_while_idle);
    RUN(reduced_motion_snaps);
    RUN(switch_animates_pill_then_stops);
    RUN(unknown_layout_shows_no_accent);
    RUN(dynamic_width_three_and_four_languages);
    RUN(high_contrast_is_opaque);
    RUN(interface_scale_and_alignment);
    RUN(suggestion_surface_opens_from_the_island);
    RUN(suggestion_buttons);
    RUN(mixed_and_long_suggestions_stay_bounded);
    RUN(feedback_is_brief_and_click_through);
    RUN(vazirmatn_weights_and_persian_shaping);
    RUN(hugeicons_resource_has_every_role);
    return TEST_SUMMARY();
}
