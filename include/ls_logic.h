/*
 * LangSwitch: platform-independent logic.
 *
 * Everything in this header is pure C99 with no Windows dependency, so it is
 * unit tested on every platform: label generation for keyboard layouts,
 * capsule geometry, monitor placement, color contrast and the startup
 * command line.
 */
#ifndef LS_LOGIC_H
#define LS_LOGIC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <wchar.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- design constants (device independent pixels, 100% scaling) ---- */

#define LS_TOP_MARGIN_DIP     12.0f
#define LS_HEIGHT_DIP         34.0f
#define LS_OUTER_RADIUS_DIP   17.0f
#define LS_INNER_RADIUS_DIP   13.0f
#define LS_PADDING_DIP         4.0f
#define LS_GAP_DIP             2.0f
#define LS_FONT_SIZE_DIP      12.0f
#define LS_SEGMENT_MIN_DIP    51.0f   /* 2 x 51 + 2 + 2 x 4 = 112 DIP for two languages */
#define LS_SEGMENT_TEXT_PAD   10.0f   /* minimum space on each side of a label */
#define LS_MAX_LAYOUTS        16
#define LS_LABEL_MAX          12      /* bytes, UTF-8, including the terminator */

/* ---- keyboard layout labels ---- */

/* What is known about one enabled layout, in Windows order. */
typedef struct ls_layout_info {
    char lang[4];        /* ISO 639 language code, e.g. "en", "fa" ("" when unknown) */
    char region[4];      /* ISO 3166 region code, e.g. "US", "IR" ("" when unknown) */
    uint32_t layout_id;  /* anything that tells layouts of one language apart (the HKL) */
} ls_layout_info;

/* Writes one short, upper-case label per layout into labels[i].
 *  - a language that appears once gets its language code:          EN, FA, DE
 *  - one language in several regions gets language and region:     EN-US, EN-GB
 *  - several layouts with the same language and region are numbered: EN1, EN2
 * Labels are always distinct for distinct layouts; nothing is merged. */
void ls_make_labels(const ls_layout_info *in, int count, char labels[][LS_LABEL_MAX]);

/* ---- capsule geometry (DIP) ---- */

typedef struct ls_rectf { float x, y, w, h; } ls_rectf;

typedef struct ls_geometry {
    int count;
    float width, height;              /* whole capsule */
    float segment_width;
    ls_rectf segments[LS_MAX_LAYOUTS];
} ls_geometry;

/* label_widths: measured width of each label at LS_FONT_SIZE_DIP. Every segment
 * gets the same width: the larger of LS_SEGMENT_MIN_DIP and the widest label
 * plus padding. A count of 0 still gives a small empty capsule. */
void ls_compute_geometry(int count, const float *label_widths, ls_geometry *out);

/* Index of the segment under point (x, y) in DIP, or -1. Points in the gaps
 * and in the outer padding go to the nearest segment, so the whole capsule is
 * a target. Points outside the capsule return -1. */
int ls_hit_segment(const ls_geometry *g, float x, float y);

/* ---- placement on a monitor (physical pixels) ---- */

typedef struct ls_recti { int left, top, right, bottom; } ls_recti;

static inline float ls_scale_for_dpi(unsigned dpi) { return dpi ? (float)dpi / 96.0f : 1.0f; }
/* Rounds a DIP length to whole pixels at a scale, the same way CUI sizes its frame. */
int ls_dip_to_px(float dip, float scale);

/* Top-center of the work area, LS_TOP_MARGIN_DIP below its top edge. Works for
 * monitors at negative desktop coordinates. If the capsule is wider than the
 * work area it is aligned to the work area's left edge. */
void ls_place(ls_recti work, int width_px, float scale, int *x, int *y);

/* ---- color ---- */

typedef struct ls_rgb { uint8_t r, g, b; } ls_rgb;

/* WCAG relative luminance, 0..1. */
float ls_luminance(ls_rgb c);
/* WCAG contrast ratio between two colors, 1..21. */
float ls_contrast(ls_rgb a, ls_rgb b);
/* Black or white, whichever reads better on `background`. */
ls_rgb ls_text_on(ls_rgb background);

/* ---- startup command ---- */

/* Writes "\"<exe_path>\"" (the Run key value) into out. Returns false when it
 * does not fit or the path is empty or already contains a quote. */
bool ls_startup_command(const wchar_t *exe_path, wchar_t *out, size_t out_count);

#ifdef __cplusplus
}
#endif

#endif /* LS_LOGIC_H */
