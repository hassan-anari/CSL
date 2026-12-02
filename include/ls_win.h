/*
 * LangSwitch: Windows integration (keyboard, window, appearance, tray).
 */
#ifndef LS_WIN_H
#define LS_WIN_H

#include <windows.h>

#include "ls_logic.h"
#include "ls_ui.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ======================================================================
 * keyboard.c: enumeration, detection, switching, verification
 * ====================================================================== */

typedef struct ls_layout {
    HKL hkl;                        /* the layout's identity; never merged */
    char label[LS_LABEL_MAX];       /* short UTF-8 label: EN, FA, EN-US, EN2 */
    wchar_t name[128];              /* tooltip: "Persian (Iran) - Persian" */
} ls_layout;

typedef struct ls_layout_list {
    int count;
    ls_layout items[LS_MAX_LAYOUTS];
} ls_layout_list;

/* Enabled keyboard layouts for the current user, in GetKeyboardLayoutList order. */
void ls_kb_enumerate(ls_layout_list *out);
/* True when both lists hold the same layouts in the same order. */
bool ls_kb_same_list(const ls_layout_list *a, const ls_layout_list *b);
/* Index of hkl in the list, or -1. */
int ls_kb_index_of(const ls_layout_list *list, HKL hkl);

/* The window whose keyboard layout the user is typing with. */
typedef struct ls_kb_target {
    HWND top;        /* foreground top-level window */
    HWND focus;      /* window with keyboard focus in that thread (may be top) */
    DWORD thread;    /* GUI thread that owns the focus */
    DWORD process;
    HKL hkl;         /* that thread's active layout (0 when unknown) */
    bool valid;
} ls_kb_target;

/* Reads the foreground application's active layout from Windows. */
ls_kb_target ls_kb_query(void);
/* Re-reads the layout of a known thread (0 when the thread is gone). */
HKL ls_kb_thread_layout(DWORD thread);

typedef enum ls_switch_status {
    LS_SWITCH_SENT = 0,       /* request posted; verify before showing it */
    LS_SWITCH_NO_TARGET,      /* no foreground window */
    LS_SWITCH_DENIED,         /* UIPI: the target runs at a higher integrity level */
    LS_SWITCH_FAILED          /* posting failed (window destroyed, queue full) */
} ls_switch_status;

/* Asks `hwnd`'s thread to activate `hkl` with WM_INPUTLANGCHANGEREQUEST. The
 * result of the post is not a result of the switch: verify with
 * ls_kb_thread_layout. */
ls_switch_status ls_kb_request(HWND hwnd, HKL hkl);

/* ======================================================================
 * appearance.c: accent color, light/dark, contrast, motion
 * ====================================================================== */

typedef struct ls_appearance {
    ls_rgb accent;          /* UISettings Accent */
    ls_rgb accent_light2;   /* used for fills in dark mode, as Windows 11 does */
    ls_rgb accent_dark1;    /* used for fills in light mode */
    bool accent_from_winrt; /* false: DWM colorization fallback */
    bool dark;              /* system (taskbar/Start) theme is dark */
    bool high_contrast;
    COLORREF hc_window, hc_text, hc_highlight, hc_highlight_text;
    bool reduced_motion;    /* "Animation effects" off */
} ls_appearance;

bool ls_appearance_init(void);
void ls_appearance_read(ls_appearance *out);
void ls_appearance_shutdown(void);
/* The capsule colors for an appearance. */
ls_palette ls_appearance_palette(const ls_appearance *a);

/* ======================================================================
 * window.c: the layered, non-activating overlay
 * ====================================================================== */

typedef struct ls_overlay {
    HWND hwnd;
    HDC mem_dc;
    HBITMAP dib;
    HGDIOBJ old_bitmap;
    void *bits;               /* BGRA, premultiplied, top-down */
    int w, h;                 /* bitmap size (px) */
    int x, y;                 /* window position (px) */
    HMONITOR monitor;
    UINT dpi;
    bool visible;
    bool tracking_mouse;
    HWND tooltip;
    bool rgn_valid;           /* window region cache */
    int rgn_x, rgn_y, rgn_w, rgn_h, rgn_r;
} ls_overlay;

#define LS_OVERLAY_CLASS L"LangSwitch.Overlay"

/* Extended styles the overlay is created with. */
#define LS_OVERLAY_EXSTYLE (WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST)

bool ls_overlay_create(ls_overlay *o, HINSTANCE inst, WNDPROC proc, void *user);
void ls_overlay_destroy(ls_overlay *o);
/* Makes the bitmap w x h pixels (keeps it when the size is unchanged). */
bool ls_overlay_resize_bitmap(ls_overlay *o, int w, int h);
/* Pushes the bitmap to the screen at (x, y) with an overall opacity. */
bool ls_overlay_present(ls_overlay *o, int x, int y, BYTE alpha);
void ls_overlay_show(ls_overlay *o, bool show);
/* Keeps the window above other topmost windows, without activating it. */
void ls_overlay_raise(ls_overlay *o);

/* The monitor the overlay belongs on: the foreground window's, else the primary. */
HMONITOR ls_pick_monitor(HWND foreground);
/* Work area and effective DPI of a monitor. */
bool ls_monitor_info(HMONITOR mon, ls_recti *work, UINT *dpi);

/* Makes the window region the island's shape (px, window coordinates): square
 * top corners, rounded lower corners. Unchanged shapes are not re-applied. */
bool ls_overlay_set_region(ls_overlay *o, int x, int y, int w, int h, int radius);

/* Native tooltips with the full layout name, only for segments whose short
 * label is ambiguous (several layouts of one language). offset_x: where the
 * expanded geometry starts in the window (DIP). */
void ls_overlay_set_tooltips(ls_overlay *o, const ls_layout_list *list, const ls_geometry *geo, float offset_x,
                             const bool *ambiguous, float scale);

/* ======================================================================
 * tray.c: notification area icon, menu, startup registration
 * ====================================================================== */

#define LS_WM_TRAY      (WM_APP + 1)
#define LS_WM_SHOW      (WM_APP + 2)   /* another instance asks this one to show */

enum { LS_CMD_TOGGLE = 1001, LS_CMD_STARTUP = 1002, LS_CMD_EXIT = 1003 };

bool ls_tray_add(HWND owner, HICON icon);
void ls_tray_remove(HWND owner);
/* Shows the menu at the cursor; returns the chosen LS_CMD_* or 0. */
int ls_tray_menu(HWND owner, bool overlay_visible, bool startup_enabled);

#define LS_RUN_KEY   L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define LS_RUN_VALUE L"LangSwitch"

/* Startup registration under HKCU\...\Run (current user, no elevation). */
bool ls_startup_enabled(void);
bool ls_startup_set(bool enable);
/* Same, for tests: an explicit value name. */
bool ls_startup_enabled_named(const wchar_t *value_name);
bool ls_startup_set_named(const wchar_t *value_name, bool enable);

#ifdef __cplusplus
}
#endif

#endif /* LS_WIN_H */
