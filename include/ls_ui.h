/*
 * LangSwitch: the capsule, drawn and hit tested with CUI.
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
    bool high_contrast;       /* system high contrast: opaque, no idle fade */
    bool reduced_motion;      /* animations snap */
} ls_palette;

/* What the capsule shows this frame. */
typedef struct ls_view {
    int count;
    const char *labels[LS_MAX_LAYOUTS];   /* UTF-8 */
    int active;                           /* index of the verified active layout, -1 if unknown */
    cui_font font;
    ls_palette palette;
} ls_view;

typedef struct ls_frame_result {
    int clicked;        /* segment clicked this frame, or -1 */
    int hovered;        /* segment under the pointer, or -1 */
    float visibility;   /* 0 idle .. 1 hover; the host applies it as window opacity */
    uint8_t window_alpha; /* 0..255 opacity for the layered window */
} ls_frame_result;

#define LS_IDLE_OPACITY       0.40f
#define LS_HOVER_DURATION     0.17f    /* spring period: ~150 ms to settle visually */
#define LS_SWITCH_DURATION    0.22f

/* Size of the capsule for a view, in DIP (measures labels with CUI). */
void ls_ui_measure(cui_ctx *ui, const ls_view *view, ls_geometry *out);

/* Builds one frame. Call between cui_begin_frame and cui_end_frame, with a
 * viewport the size ls_ui_measure returned. */
ls_frame_result ls_ui_frame(cui_ctx *ui, const ls_view *view);

/* Prepares a CUI context for the capsule: transparent background, no
 * default page chrome, reduced motion as given. Call when settings change. */
void ls_ui_apply_settings(cui_ctx *ui, const ls_palette *palette);

#ifdef __cplusplus
}
#endif

#endif /* LS_UI_H */
