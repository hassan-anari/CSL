/*
 * LangSwitch: the Dynamic Island, drawn and hit tested with CUI.
 *
 * This file only talks to CUI, never to Windows, so the same code draws the
 * real overlay (through the software renderer into a layered window) and the
 * images the tests check.
 */
#ifndef LS_UI_H
#define LS_UI_H

#include <cui/cui.h>

#include "ls_logic.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Colors and system settings the capsule follows. */
typedef struct ls_palette {
    ls_rgb accent;            /* active segment fill (from the Windows accent) */
    ls_rgb accent_text;       /* label on the accent (black or white by contrast) */
    ls_rgb surface;           /* capsule fill */
    uint8_t surface_alpha;    /* capsule fill opacity at full (hover) visibility */
    ls_rgb text;              /* inactive labels */
    ls_rgb border;            /* capsule outline */
    uint8_t border_alpha;
    bool high_contrast;       /* system high contrast: opaque system colors */
    bool reduced_motion;      /* animations snap */
} ls_palette;

/* A correction surface in the island (same visual system as the switcher). */
typedef enum ls_notice_kind { LS_NOTICE_NONE = 0, LS_NOTICE_SUGGESTION, LS_NOTICE_RESULT } ls_notice_kind;

typedef struct ls_notice {
    ls_notice_kind kind;
    const char *from_label, *to_label;  /* "EN", "FA" */
    const char *original;               /* UTF-8, bounded preview */
    const char *corrected;              /* UTF-8, bounded preview */
    bool cut;                           /* previews are shortened */
    const char *message;                /* result: "Corrected", "Layout not switched", ... */
    bool success;
} ls_notice;

#define LS_NOTICE_MAX_WIDTH_DIP   340.0f
#define LS_NOTICE_MIN_WIDTH_DIP   220.0f
#define LS_NOTICE_PAD_DIP          12.0f
#define LS_NOTICE_LINES             3     /* corrected text: lines shown before "…" */

/* What the capsule shows this frame. */
typedef struct ls_view {
    int count;
    const char *labels[LS_MAX_LAYOUTS];   /* UTF-8 */
    int active;                           /* index of the verified active layout, -1 if unknown */
    cui_font font;
    ls_palette palette;
    ls_notice notice;
} ls_view;

typedef struct ls_frame_result {
    int clicked;          /* segment left-clicked this frame, or -1 */
    int right_clicked;    /* segment right-clicked this frame, or -1 */
    int hovered;          /* segment under the pointer, or -1 */
    bool pointer_inside;  /* pointer over the visible island */
    ls_island_state state;
    float progress;       /* expansion as drawn, 0 collapsed .. 1 expanded */
    ls_rectf island;      /* the visible island in the canvas (DIP); the host
                           * makes this the window region, so drawing, hit
                           * testing and input always agree */
    float island_radius;  /* lower corner radius of `island` (DIP) */
    float wake_after;     /* seconds until a timed change (collapse delay), < 0 none */
    bool apply, dismiss;  /* suggestion buttons clicked this frame */
    float notice_progress;/* 0 switcher .. 1 correction surface */
} ls_frame_result;

#define LS_SWITCH_DURATION    0.22f    /* accent pill slide */

/* Expanded geometry for a view, in DIP (measures labels with CUI). */
void ls_ui_measure(cui_ctx *ui, const ls_view *view, ls_geometry *out);

/* Size of the canvas (and the native window) for a view, in DIP: wide and
 * tall enough for every state, so the window never moves or resizes while
 * the island animates inside it. */
void ls_ui_canvas_size(cui_ctx *ui, const ls_view *view, float *w, float *h);

/* Builds one frame. Call between cui_begin_frame and cui_end_frame, with a
 * viewport the size ls_ui_canvas_size returned. `island` keeps the state
 * machine between frames. */
ls_frame_result ls_ui_frame(cui_ctx *ui, const ls_view *view, ls_island *island, bool visible);

/* Prepares a CUI context for the island: transparent background and reduced
 * motion as given. Call when settings change. */
void ls_ui_apply_settings(cui_ctx *ui, const ls_palette *palette);

#ifdef __cplusplus
}
#endif

#endif /* LS_UI_H */
