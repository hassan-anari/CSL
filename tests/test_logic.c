/* Unit tests for the platform-independent logic: labels, geometry, placement,
 * contrast and the startup command line. */
#include "ls_logic.h"
#include "ls_test.h"

#include <wchar.h>

static void labels(const ls_layout_info *in, int n, char out[][LS_LABEL_MAX]) { ls_make_labels(in, n, out); }

static int all_distinct(char l[][LS_LABEL_MAX], int n) {
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (!strcmp(l[i], l[j])) return 0;
    return 1;
}

TEST(labels_single_language) {
    ls_layout_info in[] = { { "en", "US", 0x04090409 } };
    char l[1][LS_LABEL_MAX];
    labels(in, 1, l);
    CHECK_STR(l[0], "EN");
}

TEST(labels_two_languages) {
    ls_layout_info in[] = { { "en", "US", 0x04090409 }, { "fa", "IR", 0x04290429 } };
    char l[2][LS_LABEL_MAX];
    labels(in, 2, l);
    CHECK_STR(l[0], "EN");
    CHECK_STR(l[1], "FA");
}

TEST(labels_four_languages_keep_order) {
    ls_layout_info in[] = { { "en", "US", 1 }, { "fa", "IR", 2 }, { "de", "DE", 3 }, { "fr", "FR", 4 } };
    char l[4][LS_LABEL_MAX];
    labels(in, 4, l);
    CHECK_STR(l[0], "EN"); CHECK_STR(l[1], "FA"); CHECK_STR(l[2], "DE"); CHECK_STR(l[3], "FR");
}

TEST(labels_same_language_different_regions) {
    ls_layout_info in[] = { { "en", "US", 1 }, { "fa", "IR", 2 }, { "en", "GB", 3 } };
    char l[3][LS_LABEL_MAX];
    labels(in, 3, l);
    CHECK_STR(l[0], "EN-US"); CHECK_STR(l[1], "FA"); CHECK_STR(l[2], "EN-GB");
}

TEST(labels_same_language_same_region_are_numbered) {
    /* US and US-Dvorak: same language and region, different layouts */
    ls_layout_info in[] = { { "en", "US", 0x04090409 }, { "en", "US", 0xF0020409 } };
    char l[2][LS_LABEL_MAX];
    labels(in, 2, l);
    CHECK_STR(l[0], "EN1"); CHECK_STR(l[1], "EN2");
}

TEST(labels_mixed_duplicates_never_merge) {
    ls_layout_info in[] = { { "en", "US", 1 }, { "en", "US", 2 }, { "en", "GB", 3 }, { "fa", "IR", 4 }, { "fa", "IR", 5 } };
    char l[5][LS_LABEL_MAX];
    labels(in, 5, l);
    CHECK(all_distinct(l, 5));
    CHECK_STR(l[2], "EN-GB");
    CHECK_STR(l[3], "FA1"); CHECK_STR(l[4], "FA2");
}

TEST(labels_unknown_language) {
    ls_layout_info in[] = { { "", "", 1 }, { "", "", 2 } };
    char l[2][LS_LABEL_MAX];
    labels(in, 2, l);
    CHECK(all_distinct(l, 2));
}

TEST(expanded_two_segments_is_162_dip) {
    float w[2] = { 20, 20 };
    ls_geometry g;
    ls_compute_geometry(2, w, &g);
    CHECK_NEAR(g.width, 162, 0.01);
    CHECK_NEAR(g.height, 46, 0.01);
    CHECK_NEAR(g.segments[0].x, 7, 0.01);
    CHECK_NEAR(g.segments[1].x, 7 + 73 + 2, 0.01);
    CHECK_NEAR(g.segments[0].h, 32, 0.01);        /* 46 - 2 x 7, inside the 31-34 target */
    CHECK_NEAR(g.segments[0].y, 7, 0.01);
}

TEST(expanded_grows_with_count) {
    float w[4] = { 20, 20, 20, 20 };
    ls_geometry g1, g3, g4;
    ls_compute_geometry(1, w, &g1);
    ls_compute_geometry(3, w, &g3);
    ls_compute_geometry(4, w, &g4);
    CHECK_NEAR(g1.width, 14 + 73, 0.01);
    CHECK_NEAR(g3.width, 14 + 3 * 73 + 2 * 2, 0.01);
    CHECK_NEAR(g4.width - g3.width, 75, 0.01);
}

TEST(expanded_wide_label_widens_all_segments) {
    float w[2] = { 20, 52 };   /* "EN-US" at 14 DIP */
    ls_geometry g;
    ls_compute_geometry(2, w, &g);
    CHECK_NEAR(g.segment_width, 52 + 28, 0.01);
    CHECK_NEAR(g.segments[0].w, g.segments[1].w, 0.001);
}

TEST(island_radii) {
    CHECK_NEAR(LS_OUTER_RADIUS_DIP, 23, 0.001);           /* lower container corners */
    CHECK_NEAR(LS_INNER_RADIUS_DIP, 16, 0.001);           /* segments: a full pill on 32 */
    CHECK_NEAR(LS_INNER_RADIUS_DIP * 2, LS_HEIGHT_DIP - 2 * LS_PADDING_DIP, 0.001);
    { volatile float r = LS_COLLAPSED_RADIUS_DIP; CHECK(r >= 18 && r <= 22); }
    CHECK_NEAR(LS_TOP_MARGIN_DIP, 0, 0.0001);
}

TEST(collapsed_geometry) {
    ls_collapsed c;
    ls_compute_collapsed(20, &c);                         /* "EN" at 14 DIP */
    CHECK_NEAR(c.width, 70, 0.01);
    CHECK_NEAR(c.height, 30, 0.01);
    CHECK_NEAR(c.pill.x, 4, 0.01);
    CHECK_NEAR(c.pill.w, 62, 0.01);
    CHECK_NEAR(c.pill.h, 22, 0.01);
    ls_compute_collapsed(52, &c);                         /* "EN-US": grows to fit */
    CHECK_NEAR(c.width, 52 + 2 * (4 + 12), 0.01);
    ls_compute_collapsed(0, &c);
    CHECK_NEAR(c.width, 70, 0.01);
}

TEST(geometry_empty) {
    ls_geometry g;
    ls_compute_geometry(0, NULL, &g);
    CHECK(g.count == 0);
    CHECK(g.width > 0);
    CHECK(ls_hit_segment(&g, 5, 5) == -1);
}

TEST(hit_testing) {
    float w[3] = { 20, 20, 20 };
    ls_geometry g;
    ls_compute_geometry(3, w, &g);
    CHECK(ls_hit_segment(&g, 10, 23) == 0);
    CHECK(ls_hit_segment(&g, 1, 23) == 0);             /* outer padding */
    CHECK(ls_hit_segment(&g, 7 + 73 + 0.5f, 23) == 0); /* first half of the gap */
    CHECK(ls_hit_segment(&g, 7 + 73 + 1.5f, 23) == 1); /* second half */
    CHECK(ls_hit_segment(&g, g.width - 1, 23) == 2);
    CHECK(ls_hit_segment(&g, g.width + 1, 23) == -1);
    CHECK(ls_hit_segment(&g, 10, -1) == -1);
}

TEST(dpi_scaling_levels) {
    unsigned dpis[] = { 96, 120, 144, 168, 192 };
    int heights[] = { 46, 58, 69, 81, 92 };
    int widths[] = { 162, 203, 243, 284, 324 };
    int collapsed[] = { 30, 38, 45, 53, 60 };
    for (int i = 0; i < 5; i++) {
        float s = ls_scale_for_dpi(dpis[i]);
        CHECK(ls_dip_to_px(LS_HEIGHT_DIP, s) == heights[i]);
        CHECK(ls_dip_to_px(162, s) == widths[i]);
        CHECK(ls_dip_to_px(LS_COLLAPSED_HEIGHT_DIP, s) == collapsed[i]);
    }
    CHECK_NEAR(ls_scale_for_dpi(0), 1.0, 0.0001);
}

TEST(placement_attached_to_top_center) {
    ls_recti work = { 0, 0, 1920, 1040 };
    int x, y;
    ls_place(work, 162, 1.0f, &x, &y);
    CHECK(x == (1920 - 162) / 2);
    CHECK(y == 0);
    ls_place(work, 243, 1.5f, &x, &y);
    CHECK(x == (1920 - 243) / 2);
    CHECK(y == 0);
}

TEST(placement_negative_coordinates) {
    ls_recti left = { -2560, -200, 0, 1240 };   /* monitor left of and above the primary */
    int x, y;
    ls_place(left, 324, 2.0f, &x, &y);
    CHECK(x == -2560 + (2560 - 324) / 2);
    CHECK(y == -200);
}

TEST(placement_respects_work_area_top) {
    ls_recti work = { 0, 48, 1920, 1080 };      /* taskbar at the top */
    int x, y;
    ls_place(work, 162, 1.25f, &x, &y);
    CHECK(y == 48);
}

TEST(placement_wider_than_work_area) {
    ls_recti work = { 100, 0, 200, 600 };
    int x, y;
    ls_place(work, 300, 1.0f, &x, &y);
    CHECK(x == 100);
}

/* ---- state machine ---- */

static ls_island_output step(ls_island *s, double now, bool inside, float progress) {
    ls_island_input in;
    memset(&in, 0, sizeof in);
    in.now = now; in.visible = true; in.pointer_inside = inside; in.progress = progress;
    return ls_island_step(s, &in);
}

TEST(island_expands_on_enter_and_collapses_after_delay) {
    ls_island s;
    ls_island_init(&s);
    ls_island_output o = step(&s, 0.0, false, 0.0f);
    CHECK(o.state == LS_ISLAND_COLLAPSED && o.target == 0.0f && o.wake_after < 0);
    o = step(&s, 1.0, true, 0.0f);
    CHECK(o.state == LS_ISLAND_EXPANDING && o.target == 1.0f);
    o = step(&s, 1.1, true, 0.6f);
    CHECK(o.state == LS_ISLAND_EXPANDING);
    o = step(&s, 1.3, true, 1.0f);
    CHECK(o.state == LS_ISLAND_EXPANDED);
    o = step(&s, 2.0, false, 1.0f);            /* left: held open for the delay */
    CHECK(o.state == LS_ISLAND_EXPANDED && o.target == 1.0f);
    CHECK_NEAR(o.wake_after, LS_COLLAPSE_DELAY, 0.001);
    o = step(&s, 2.15, false, 1.0f);
    CHECK(o.target == 1.0f);
    CHECK_NEAR(o.wake_after, 0.05, 0.001);
    o = step(&s, 2.21, false, 1.0f);           /* delay over */
    CHECK(o.state == LS_ISLAND_COLLAPSING && o.target == 0.0f && o.wake_after < 0);
    o = step(&s, 2.5, false, 0.0f);
    CHECK(o.state == LS_ISLAND_COLLAPSED);
}

TEST(island_reenter_during_delay_and_collapse_reverses) {
    ls_island s;
    ls_island_init(&s);
    step(&s, 0.0, true, 1.0f);
    step(&s, 1.0, false, 1.0f);                /* delay starts */
    ls_island_output o = step(&s, 1.1, true, 1.0f);
    CHECK(o.target == 1.0f && o.wake_after < 0);
    o = step(&s, 1.2, false, 1.0f);            /* a fresh delay, not the old one */
    CHECK_NEAR(o.wake_after, LS_COLLAPSE_DELAY, 0.001);
    o = step(&s, 1.5, false, 0.7f);            /* collapsing */
    CHECK(o.state == LS_ISLAND_COLLAPSING);
    o = step(&s, 1.55, true, 0.5f);            /* re-entry mid-collapse reverses */
    CHECK(o.state == LS_ISLAND_EXPANDING && o.target == 1.0f);
}

TEST(island_hidden_and_correction_states) {
    ls_island s;
    ls_island_init(&s);
    ls_island_input in;
    memset(&in, 0, sizeof in);
    in.visible = false;
    CHECK(ls_island_step(&s, &in).state == LS_ISLAND_HIDDEN);
    in.visible = true; in.suggestion = true; in.now = 1.0;
    ls_island_output o = ls_island_step(&s, &in);
    CHECK(o.state == LS_ISLAND_CORRECTION_SUGGESTION && o.target == 1.0f);
    in.suggestion = false; in.result = true;
    CHECK(ls_island_step(&s, &in).state == LS_ISLAND_CORRECTION_RESULT);
    CHECK(strcmp(ls_island_state_name(LS_ISLAND_EXPANDING), "EXPANDING") == 0);
}

TEST(contrast_text_choice) {
    ls_rgb white = { 255, 255, 255 }, black = { 0, 0, 0 };
    CHECK_NEAR(ls_contrast(white, black), 21.0, 0.01);
    CHECK_NEAR(ls_contrast(white, white), 1.0, 0.001);
    ls_rgb dark_blue = { 0, 90, 158 }, light_blue = { 153, 235, 255 }, yellow = { 255, 185, 0 }, purple = { 107, 0, 143 };
    CHECK(ls_text_on(dark_blue).r == 255);
    CHECK(ls_text_on(light_blue).r == 0);
    CHECK(ls_text_on(yellow).r == 0);
    CHECK(ls_text_on(purple).r == 255);
    /* whichever is picked meets WCAG AA for large/bold UI text (3:1) on any accent */
    for (int r = 0; r < 256; r += 51) for (int g = 0; g < 256; g += 51) for (int b = 0; b < 256; b += 51) {
        ls_rgb c = { (uint8_t)r, (uint8_t)g, (uint8_t)b };
        CHECK(ls_contrast(c, ls_text_on(c)) >= 4.5f);
    }
}

TEST(startup_command_quotes_paths_with_spaces) {
    wchar_t out[64];
    CHECK(ls_startup_command(L"C:\\Program Files\\Lang Switch\\LangSwitch.exe", out, 64));
    CHECK(wcscmp(out, L"\"C:\\Program Files\\Lang Switch\\LangSwitch.exe\"") == 0);
    CHECK(!ls_startup_command(L"", out, 64));
    CHECK(!ls_startup_command(L"C:\\a\"b.exe", out, 64));
    CHECK(!ls_startup_command(L"C:\\very\\long\\path.exe", out, 8));
}

int main(void) {
    RUN(labels_single_language);
    RUN(labels_two_languages);
    RUN(labels_four_languages_keep_order);
    RUN(labels_same_language_different_regions);
    RUN(labels_same_language_same_region_are_numbered);
    RUN(labels_mixed_duplicates_never_merge);
    RUN(labels_unknown_language);
    RUN(expanded_two_segments_is_162_dip);
    RUN(expanded_grows_with_count);
    RUN(expanded_wide_label_widens_all_segments);
    RUN(island_radii);
    RUN(collapsed_geometry);
    RUN(geometry_empty);
    RUN(hit_testing);
    RUN(dpi_scaling_levels);
    RUN(placement_attached_to_top_center);
    RUN(placement_negative_coordinates);
    RUN(placement_respects_work_area_top);
    RUN(placement_wider_than_work_area);
    RUN(island_expands_on_enter_and_collapses_after_delay);
    RUN(island_reenter_during_delay_and_collapse_reverses);
    RUN(island_hidden_and_correction_states);
    RUN(contrast_text_choice);
    RUN(startup_command_quotes_paths_with_spaces);
    return TEST_SUMMARY();
}
