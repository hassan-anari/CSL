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

TEST(geometry_two_segments_is_112_dip) {
    float w[2] = { 16, 16 };
    ls_geometry g;
    ls_compute_geometry(2, w, &g);
    CHECK_NEAR(g.width, 112, 0.01);
    CHECK_NEAR(g.height, 34, 0.01);
    CHECK_NEAR(g.segments[0].x, 4, 0.01);
    CHECK_NEAR(g.segments[1].x, 4 + 51 + 2, 0.01);
    CHECK_NEAR(g.segments[0].h, 26, 0.01);   /* 34 - 2 x 4: inner radius 13 makes a full pill */
}

TEST(geometry_grows_with_count) {
    float w[4] = { 16, 16, 16, 16 };
    ls_geometry g1, g3, g4;
    ls_compute_geometry(1, w, &g1);
    ls_compute_geometry(3, w, &g3);
    ls_compute_geometry(4, w, &g4);
    CHECK_NEAR(g1.width, 59, 0.01);
    CHECK_NEAR(g3.width, 8 + 3 * 51 + 2 * 2, 0.01);
    CHECK_NEAR(g4.width - g3.width, 53, 0.01);
}

TEST(geometry_wide_label_widens_all_segments) {
    float w[2] = { 16, 40 };   /* "EN-US" */
    ls_geometry g;
    ls_compute_geometry(2, w, &g);
    CHECK_NEAR(g.segment_width, 60, 0.01);
    CHECK_NEAR(g.segments[0].w, g.segments[1].w, 0.001);
}

TEST(geometry_radii_are_full_capsule) {
    CHECK_NEAR(LS_OUTER_RADIUS_DIP * 2, LS_HEIGHT_DIP, 0.001);
    CHECK_NEAR(LS_INNER_RADIUS_DIP * 2, LS_HEIGHT_DIP - 2 * LS_PADDING_DIP, 0.001);
}

TEST(geometry_empty) {
    ls_geometry g;
    ls_compute_geometry(0, NULL, &g);
    CHECK(g.count == 0);
    CHECK(g.width > 0);
    CHECK(ls_hit_segment(&g, 5, 5) == -1);
}

TEST(hit_testing) {
    float w[3] = { 16, 16, 16 };
    ls_geometry g;
    ls_compute_geometry(3, w, &g);
    CHECK(ls_hit_segment(&g, 10, 17) == 0);
    CHECK(ls_hit_segment(&g, 1, 17) == 0);            /* outer padding */
    CHECK(ls_hit_segment(&g, 4 + 51 + 0.5f, 17) == 0); /* first half of the gap */
    CHECK(ls_hit_segment(&g, 4 + 51 + 1.5f, 17) == 1); /* second half */
    CHECK(ls_hit_segment(&g, g.width - 1, 17) == 2);
    CHECK(ls_hit_segment(&g, g.width + 1, 17) == -1);
    CHECK(ls_hit_segment(&g, 10, -1) == -1);
}

TEST(dpi_scaling_levels) {
    unsigned dpis[] = { 96, 120, 144, 168, 192 };
    int heights[] = { 34, 43, 51, 60, 68 };
    int widths[] = { 112, 140, 168, 196, 224 };
    for (int i = 0; i < 5; i++) {
        float s = ls_scale_for_dpi(dpis[i]);
        CHECK(ls_dip_to_px(LS_HEIGHT_DIP, s) == heights[i]);
        CHECK(ls_dip_to_px(112, s) == widths[i]);
    }
    CHECK_NEAR(ls_scale_for_dpi(0), 1.0, 0.0001);
}

TEST(placement_centered_primary) {
    ls_recti work = { 0, 0, 1920, 1040 };
    int x, y;
    ls_place(work, 112, 1.0f, &x, &y);
    CHECK(x == (1920 - 112) / 2);
    CHECK(y == 12);
    ls_place(work, 168, 1.5f, &x, &y);
    CHECK(x == (1920 - 168) / 2);
    CHECK(y == 18);
}

TEST(placement_negative_coordinates) {
    ls_recti left = { -2560, -200, 0, 1240 };   /* monitor left of and above the primary */
    int x, y;
    ls_place(left, 224, 2.0f, &x, &y);
    CHECK(x == -2560 + (2560 - 224) / 2);
    CHECK(y == -200 + 24);
}

TEST(placement_respects_work_area_top) {
    ls_recti work = { 0, 48, 1920, 1080 };      /* taskbar at the top */
    int x, y;
    ls_place(work, 112, 1.25f, &x, &y);
    CHECK(y == 48 + 15);
}

TEST(placement_wider_than_work_area) {
    ls_recti work = { 100, 0, 200, 600 };
    int x, y;
    ls_place(work, 300, 1.0f, &x, &y);
    CHECK(x == 100);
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
    RUN(geometry_two_segments_is_112_dip);
    RUN(geometry_grows_with_count);
    RUN(geometry_wide_label_widens_all_segments);
    RUN(geometry_radii_are_full_capsule);
    RUN(geometry_empty);
    RUN(hit_testing);
    RUN(dpi_scaling_levels);
    RUN(placement_centered_primary);
    RUN(placement_negative_coordinates);
    RUN(placement_respects_work_area_top);
    RUN(placement_wider_than_work_area);
    RUN(contrast_text_choice);
    RUN(startup_command_quotes_paths_with_spaces);
    return TEST_SUMMARY();
}
