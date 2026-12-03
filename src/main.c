/*
 * LangSwitch: application lifecycle and state.
 *
 * One thread, one message loop, no busy waiting:
 *  - a hidden tray window owns the timers, the notification icon and the
 *    system broadcasts (settings, display, power, Explorer restarts);
 *  - the overlay window takes the mouse and is drawn with CUI on demand;
 *  - the active layout is re-read from Windows on foreground changes
 *    (EVENT_SYSTEM_FOREGROUND) and by a 100 ms poll, because Windows sends no
 *    cross-process notification when another application's layout changes;
 *  - frames are drawn only when something changed or an animation runs.
 *
 * The highlighted segment always comes from GetKeyboardLayout on the focused
 * thread of the foreground application, never from what was clicked.
 */
#include "ls_win.h"

#include <cui/cui_render.h>

#include <commctrl.h>
#include <shellapi.h>
#include <stdio.h>
#include <wtsapi32.h>
#include <string.h>

#define LS_TRAY_CLASS      L"LangSwitch.Tray"
#define LS_MUTEX_NAME      L"Local\\LangSwitch.SingleInstance.9b0f3c2e"

#define LS_TIMER_POLL      1
#define LS_TIMER_ANIM      2
#define LS_TIMER_VERIFY    3
#define LS_POLL_MS         100        /* active layout: well inside the 200 ms target */
#define LS_LIST_EVERY      10         /* layout list: every 10th poll (1 s) */
#define LS_ANIM_MS         15
#define LS_VERIFY_MS       15
#define LS_VERIFY_FALLBACK_MS 150     /* then ask the focus window directly, once */
#define LS_VERIFY_TIMEOUT_MS  600
#define LS_TIMER_SMART     4          /* smart correction: typing pause */
#define LS_TIMER_NOTICE    5          /* result surface: back to the switcher */
#define LS_TIMER_EXPIRE    6          /* a suggestion nobody acted on */
#define LS_TIMER_SETTLE    7          /* after a correction: the caret is checked once more */
#define LS_TIMER_POINTER   8          /* bounded pointer polling for intentional activation */
#define LS_POINTER_NEAR_MS 30         /* pointer near the island, or the island not idle */
#define LS_POINTER_FAR_MS  120        /* pointer far away: position only, no rendering */
#define LS_POINTER_NEAR_DIP 48.0f
#define LS_SMART_PAUSE_MS  700
#define LS_RESULT_MS       ((UINT)(LS_FEEDBACK_SECONDS * 1000))
#define LS_SUGGEST_EXPIRE_MS 12000
#define LS_HOTKEY_FIX      1          /* Ctrl+Alt+Space: correct the selection */
#define LS_HOTKEY_UNDO     2          /* Ctrl+Alt+Backspace: undo the last correction */
#define LS_HOTKEY_ISLAND   3          /* Ctrl+Alt+I: open the island (Keyboard Shortcut Only, or any time) */
#define LS_HOTKEY_ACCEPT   4          /* Ctrl+Alt+Enter: apply the suggestion (registered only while one is shown) */
#define LS_HOTKEY_DISMISS  5          /* Ctrl+Alt+Escape: dismiss it (likewise) */

/* Embedded resources (resources/langswitch.rc) */
#define LS_RES_FONT_FIRST  10         /* Vazirmatn Regular, Medium, SemiBold, Bold: 10..13 */
#define LS_RES_ICONS       14         /* Hugeicons subset */

/* Automatic smart correction stays locked until the independent accuracy
 * evaluation (docs/accuracy-report.md) meets its acceptance targets. */
#define LS_AUTO_GATE_PASSED 0
static bool g_auto_gate = LS_AUTO_GATE_PASSED;   /* a variable, so the code paths stay compiled and analyzed */

typedef struct ls_pending {
    bool active;
    HKL want;
    DWORD thread;
    HWND top, focus;
    bool fallback_sent;
    ULONGLONG start;
} ls_pending;

static struct {
    HINSTANCE inst;
    DWORD pid;
    HWND tray;
    ls_overlay ov;
    UINT msg_taskbar_created;
    HICON icon_small;
    HWINEVENTHOOK fg_hook;

    cui_ctx *ui;
    cui_sw_renderer *sw;
    cui_font font;
    cui_font fonts[LS_TYPE_COUNT];
    float cap_ratio;
    ls_interaction_config interaction;
    bool interactive;           /* the overlay takes input (else WS_EX_TRANSPARENT) */
    bool open_request;          /* activation shortcut pressed */
    bool hotkey_island, hotkey_accept, hotkey_dismiss;
    UINT pointer_ms;            /* current polling interval */
    bool ptr_in_idle, ptr_in_island, ptr_buttons, ptr_alt, ptr_near;
    ls_rectf last_idle, last_island;
    float last_idle_r, last_island_r;
    ls_island_state last_state;
    bool btn_latch;             /* a press seen by polling, not yet given to a frame */

    ls_layout_list layouts;
    int active;                 /* index into layouts, from Windows; -1 unknown */
    ls_appearance appearance;
    ls_palette palette;
    ls_pending pending;

    HMONITOR monitor;
    ls_recti work;
    UINT dpi;
    ls_geometry geo;
    float canvas_w, canvas_h;
    bool tooltips_dirty;
    ls_island island;

    bool want_visible;
    bool anim_timer;

    /* correction */
    ls_prefs prefs;
    ls_fix fix;                 /* the pending suggestion / last transaction */
    bool fix_switching;         /* waiting to verify the layout after a replacement */
    ls_notice notice;
    char notice_msg[64];
    HWINEVENTHOOK text_hook, focus_hook;
    bool hotkey_fix, hotkey_undo;
    uint32_t dismissed[8];
    int dismissed_next;
    DWORD last_app_pid;         /* foreground application other than LangSwitch */
    unsigned poll_count;
    LARGE_INTEGER qpf, last_frame;
} g;

/* ---------------------------------------------------------------------- */

static float ls__scale(void) { return ls_scale_for_dpi(g.dpi); }

static void ls__update_monitor(HWND foreground) {
    HMONITOR mon = ls_pick_monitor(foreground);
    ls_recti work;
    UINT dpi = 96;
    if (!ls_monitor_info(mon, &work, &dpi)) {
        mon = ls_pick_monitor(NULL);
        if (!ls_monitor_info(mon, &work, &dpi)) return;
    }
    if (mon != g.monitor || dpi != g.dpi || memcmp(&work, &g.work, sizeof work) != 0) g.tooltips_dirty = true;
    g.monitor = mon;
    g.work = work;
    g.dpi = dpi;
}

/* Mouse buttons from polling alone (no hook): held now (high bit), or pressed
 * and released since the last poll (low bit). A quick click lasts less than
 * one polling interval, so the low bit is what lets a click during the hover
 * dwell cancel the activation. A press seen by a poll is latched until the
 * next frame consumes it, so polling and drawing never lose it between them. */
static bool ls__buttons_poll(void) {
    SHORT l = GetAsyncKeyState(VK_LBUTTON), r = GetAsyncKeyState(VK_RBUTTON), m = GetAsyncKeyState(VK_MBUTTON);
    bool held = ((l | r | m) & 0x8000) != 0;
    if (((l | r | m) & 0x0001) != 0 || held) g.btn_latch = true;
    return held;
}

static bool ls__buttons_take(void) {
    bool held = ls__buttons_poll();
    bool any = held || g.btn_latch;
    g.btn_latch = false;
    return any;
}

/* The pointer in canvas DIP, read now (GetCursorPos / GetAsyncKeyState):
 * used only to decide intentional activation, never stored. */
static ls_pointer ls__pointer(void) {
    ls_pointer p;
    memset(&p, 0, sizeof p);
    p.valid = true;
    POINT pt;
    float s = ls__scale();
    if (GetCursorPos(&pt) && g.ov.visible) {
        p.x = (float)(pt.x - g.ov.x) / s;
        p.y = (float)(pt.y - g.ov.y) / s;
    } else {
        p.x = p.y = -1e6f;
    }
    p.buttons = ls__buttons_take();
    p.alt = g.interaction.method == LS_ACTIVATE_ALT && (GetAsyncKeyState(VK_MENU) & 0x8000);
    return p;
}

static ls_view ls__view(void) {
    ls_view v;
    memset(&v, 0, sizeof v);
    v.count = g.layouts.count;
    for (int i = 0; i < v.count; i++) v.labels[i] = g.layouts.items[i].label;
    v.active = g.active;
    v.font = g.font;
    memcpy(v.fonts, g.fonts, sizeof g.fonts);
    v.cap_ratio = g.cap_ratio;
    v.scale = 1.0f;
    v.show_settings = true;
    v.interaction_set = true;
    v.interaction = g.interaction;
    v.pointer = ls__pointer();
    v.open_request = g.open_request;
    v.palette = g.palette;
    v.notice = g.notice;
    return v;
}

static void ls__request_switch(int index);
static void ls__open_settings(void);
static void ls__fix_from_segment(int index);
static void ls__fix_apply_pending(void);
static void ls__fix_dismiss(void);
static void ls__fix_result_layout(bool switched);

/* Layouts whose short label does not identify them alone (EN-US, EN1, ...):
 * the only ones that get a tooltip. */
static void ls__ambiguous(bool *out) {
    for (int i = 0; i < g.layouts.count; i++) {
        out[i] = false;
        const char *a = g.layouts.items[i].label;
        for (const char *c = a; *c; c++)
            if ((*c >= '0' && *c <= '9') || *c == '-' || *c == '#') out[i] = true;
    }
}

/* Draws one frame with CUI and pushes it to the layered window. */
static void ls__render(void) {
    if (!g.ov.hwnd || !g.want_visible) return;
    float scale = ls__scale();
    ls_view v = ls__view();
    ls_ui_apply_settings(g.ui, &g.palette);
    ls_geometry geo;
    ls_ui_measure(g.ui, &v, &geo);
    float cw, ch;
    ls_ui_canvas_size(g.ui, &v, &cw, &ch);
    if (geo.count != g.geo.count || geo.width != g.geo.width || cw != g.canvas_w) g.tooltips_dirty = true;
    g.geo = geo;
    g.canvas_w = cw;
    g.canvas_h = ch;

    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float dt = g.last_frame.QuadPart ? (float)((double)(now.QuadPart - g.last_frame.QuadPart) / (double)g.qpf.QuadPart) : 0.0f;
    if (dt > 0.1f) dt = 0.1f;               /* after an idle stretch: no jump */
    g.last_frame = now;

    cui_set_viewport(g.ui, cw, ch, scale);
    cui_begin_frame(g.ui, dt);
    ls_frame_result res = ls_ui_frame(g.ui, &v, &g.island, g.want_visible);
    cui_end_frame(g.ui);
    g.open_request = false;
    g.last_idle = res.idle; g.last_idle_r = res.idle_radius;
    g.last_island = res.island; g.last_island_r = res.island_radius;
    g.last_state = res.state;
    g.ptr_in_idle = ls_in_island_shape(res.idle, res.idle_radius, v.pointer.x, v.pointer.y);
    g.ptr_in_island = ls_in_island_shape(res.island, res.island_radius, v.pointer.x, v.pointer.y);
    g.ptr_buttons = v.pointer.buttons;
    g.ptr_alt = v.pointer.alt;

    const cui_draw_data *dd = cui_get_draw_data(g.ui);
    if (ls_overlay_resize_bitmap(&g.ov, dd->width_px, dd->height_px)) {
        cui_sw_render(g.sw, dd, g.ov.bits, g.ov.w, g.ov.h, g.ov.w * 4, CUI_SW_BGRA);
        /* Region = the island as drawn, so input and pixels always agree. */
        int rx = (int)(res.island.x * scale + 0.5f), rw = (int)((res.island.x + res.island.w) * scale + 0.5f) - rx;
        int rh = (int)(res.island.h * scale + 0.5f);
        ls_overlay_set_region(&g.ov, rx, 0, rw, rh, (int)(res.island_radius * scale + 0.5f));
        int x, y;
        ls_place(g.work, g.ov.w, scale, &x, &y);
        ls_overlay_present(&g.ov, x, y, 255);
        if (!g.ov.visible) ls_overlay_show(&g.ov, true);
        /* the region and pixels are in place: now the input ownership follows */
        ls_overlay_set_click_through(&g.ov, !res.interactive);
        g.interactive = res.interactive;
    }
    if (g.tooltips_dirty) {
        bool amb[LS_MAX_LAYOUTS];
        ls__ambiguous(amb);
        ls_overlay_set_tooltips(&g.ov, &g.layouts, &g.geo, (cw - geo.width) * 0.5f, amb, scale);
        g.tooltips_dirty = false;
    }

    /* Frames only while a spring moves or the collapse delay runs. */
    bool more = cui_needs_redraw(g.ui) || res.wake_after >= 0.0f;
    if (more && !g.anim_timer) { SetTimer(g.tray, LS_TIMER_ANIM, LS_ANIM_MS, NULL); g.anim_timer = true; }
    if (!more && g.anim_timer) { KillTimer(g.tray, LS_TIMER_ANIM); g.anim_timer = false; }

    if (res.clicked >= 0) ls__request_switch(res.clicked);
    if (res.right_clicked >= 0) ls__fix_from_segment(res.right_clicked);
    if (res.apply) ls__fix_apply_pending();
    if (res.dismiss) ls__fix_dismiss();
    if (res.settings) ls__open_settings();
}

/* Bounded pointer polling: it only decides when a frame is needed for
 * activation (pointer entering / leaving the island, a button or Alt
 * changing near it). Far from the island it polls slowly and renders
 * nothing; nothing about the pointer is kept or reported. */
static void ls__pointer_tick(void) {
    if (!g.want_visible || !g.ov.visible) return;
    POINT pt;
    float sc = ls__scale();
    ls_pointer p;
    memset(&p, 0, sizeof p);
    if (GetCursorPos(&pt)) { p.x = (float)(pt.x - g.ov.x) / sc; p.y = (float)(pt.y - g.ov.y) / sc; }
    else p.x = p.y = -1e6f;
    p.buttons = ls__buttons_poll() || g.btn_latch;
    p.alt = g.interaction.method == LS_ACTIVATE_ALT && (GetAsyncKeyState(VK_MENU) & 0x8000);
    bool in_idle = ls_in_island_shape(g.last_idle, g.last_idle_r, p.x, p.y);
    bool in_island = ls_in_island_shape(g.last_island, g.last_island_r, p.x, p.y);
    float m = LS_POINTER_NEAR_DIP;
    ls_rectf zone = { g.last_island.x - m, -m, g.last_island.w + 2 * m, g.last_island.h + 2 * m };
    bool is_near = p.x >= zone.x && p.x < zone.x + zone.w && p.y >= zone.y && p.y < zone.y + zone.h;
    bool changed = in_idle != g.ptr_in_idle || in_island != g.ptr_in_island ||
                   (is_near && (p.buttons != g.ptr_buttons || p.alt != g.ptr_alt));
    if (!is_near) g.btn_latch = false;          /* a click far away never affects a later visit */
    if (changed && !g.anim_timer) ls__render();
    UINT want = (is_near || g.last_state != LS_ISLAND_IDLE) ? LS_POINTER_NEAR_MS : LS_POINTER_FAR_MS;
    if (want != g.pointer_ms) { g.pointer_ms = want; SetTimer(g.tray, LS_TIMER_POINTER, want, NULL); }
    g.ptr_near = is_near;
}

/* The settings button (Phase 05 opens the settings window here). */
static void ls__open_settings(void) {
}

/* Re-reads the layout list; returns true when it changed. */
static bool ls__refresh_layouts(void) {
    ls_layout_list now;
    ls_kb_enumerate(&now);
    bool changed = !ls_kb_same_list(&now, &g.layouts);
    if (changed) {
        HKL active = g.active >= 0 && g.active < g.layouts.count ? g.layouts.items[g.active].hkl : NULL;
        g.layouts = now;
        g.active = ls_kb_index_of(&g.layouts, active);
        g.tooltips_dirty = true;
    } else {
        /* names can change with the display language; keep the fresh ones */
        g.layouts = now;
    }
    return changed;
}

/* Reads the foreground application's layout from Windows and shows it. */
static void ls__sync(bool reposition) {
    ls_kb_target t = ls_kb_query();
    bool dirty = false;
    if (t.valid && t.process != g.pid) {
        int idx = ls_kb_index_of(&g.layouts, t.hkl);
        if (idx < 0) {                     /* a layout we have not seen: re-enumerate */
            dirty |= ls__refresh_layouts();
            idx = ls_kb_index_of(&g.layouts, t.hkl);
        }
        if (idx != g.active) { g.active = idx; dirty = true; }
        if (reposition) {
            HMONITOR before = g.monitor;
            UINT dpi = g.dpi;
            ls__update_monitor(t.top);
            if (before != g.monitor || dpi != g.dpi) dirty = true;
        }
    }
    if (dirty) ls__render();
}

/* ---- switching ---- */

static void ls__request_switch(int index) {
    if (index < 0 || index >= g.layouts.count) return;
    HKL want = g.layouts.items[index].hkl;
    ls_kb_target t = ls_kb_query();
    if (!t.valid || t.process == g.pid) return;
    if (t.hkl == want) return;              /* already active: nothing to do */
    ls_switch_status st = ls_kb_request(t.top, want);
    if (st != LS_SWITCH_SENT) {
        /* Denied (elevated target, UIPI) or gone: the indicator keeps showing the
         * real layout and nothing is retried. */
        g.pending.active = false;
        ls__sync(false);
        return;
    }
    g.pending.active = true;
    g.pending.want = want;
    g.pending.thread = t.thread;
    g.pending.top = t.top;
    g.pending.focus = t.focus;
    g.pending.fallback_sent = false;
    g.pending.start = GetTickCount64();
    SetTimer(g.tray, LS_TIMER_VERIFY, LS_VERIFY_MS, NULL);
}

static void ls__verify_tick(void) {
    if (!g.pending.active) { KillTimer(g.tray, LS_TIMER_VERIFY); return; }
    ULONGLONG elapsed = GetTickCount64() - g.pending.start;
    HKL now = ls_kb_thread_layout(g.pending.thread);
    bool done = false;
    if (now == g.pending.want) {
        done = true;                                    /* verified */
    } else if (!IsWindow(g.pending.top) || now == NULL) {
        done = true;                                    /* target went away */
    } else if (!g.pending.fallback_sent && elapsed >= LS_VERIFY_FALLBACK_MS &&
               g.pending.focus && g.pending.focus != g.pending.top && IsWindow(g.pending.focus)) {
        /* Some frameworks only handle the request in the focused child. One more
         * request, then no more. */
        g.pending.fallback_sent = true;
        ls_kb_request(g.pending.focus, g.pending.want);
    } else if (elapsed >= LS_VERIFY_TIMEOUT_MS) {
        done = true;                                    /* rejected: keep the real state */
    }
    if (done) {
        g.pending.active = false;
        KillTimer(g.tray, LS_TIMER_VERIFY);
        if (g.fix_switching) {
            g.fix_switching = false;
            ls__fix_result_layout(now == g.pending.want);
        }
    }
    ls__sync(false);   /* the indicator follows Windows either way */
}

/* ---- correction ---- */

static const char *ls__lang_label(ls_lang l) { return l == LS_LANG_FA ? "FA" : l == LS_LANG_EN ? "EN" : "?"; }

static void ls__suggest_keys(bool on) {
    /* Ctrl+Alt+Enter / Ctrl+Alt+Escape exist only while a suggestion is shown,
     * so they never take those combinations from other applications otherwise */
    if (on && !g.hotkey_accept) {
        g.hotkey_accept = RegisterHotKey(g.tray, LS_HOTKEY_ACCEPT, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_RETURN) != 0;
        g.hotkey_dismiss = RegisterHotKey(g.tray, LS_HOTKEY_DISMISS, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_ESCAPE) != 0;
    } else if (!on && g.hotkey_accept) {
        UnregisterHotKey(g.tray, LS_HOTKEY_ACCEPT);
        if (g.hotkey_dismiss) UnregisterHotKey(g.tray, LS_HOTKEY_DISMISS);
        g.hotkey_accept = g.hotkey_dismiss = false;
    }
}

static void ls__show_feedback(const char *msg, bool ok, ls_feedback_icon icon) {
    ls__suggest_keys(false);
    snprintf(g.notice_msg, sizeof g.notice_msg, "%s", msg);
    memset(&g.notice, 0, sizeof g.notice);
    g.notice.kind = LS_NOTICE_RESULT;
    g.notice.message = g.notice_msg;
    g.notice.success = ok;
    g.notice.icon = icon;
    KillTimer(g.tray, LS_TIMER_EXPIRE);
    SetTimer(g.tray, LS_TIMER_NOTICE, LS_RESULT_MS, NULL);
    ls__render();
}

static void ls__show_result(const char *msg, bool ok) { ls__show_feedback(msg, ok, ok ? LS_FEEDBACK_CHECK : LS_FEEDBACK_WARNING); }

static void ls__clear_notice(void) {
    ls__suggest_keys(false);
    if (g.notice.kind == LS_NOTICE_NONE) return;
    memset(&g.notice, 0, sizeof g.notice);
    KillTimer(g.tray, LS_TIMER_NOTICE);
    KillTimer(g.tray, LS_TIMER_EXPIRE);
    ls__render();
}

static void ls__show_suggestion(void) {
    memset(&g.notice, 0, sizeof g.notice);
    g.notice.kind = LS_NOTICE_SUGGESTION;
    g.notice.from_label = ls__lang_label(g.fix.from);
    g.notice.to_label = ls__lang_label(g.fix.to);
    g.notice.original = g.fix.preview_from;
    g.notice.corrected = g.fix.preview_to;
    g.notice.cut = g.fix.preview_cut;
    KillTimer(g.tray, LS_TIMER_NOTICE);
    SetTimer(g.tray, LS_TIMER_EXPIRE, LS_SUGGEST_EXPIRE_MS, NULL);   /* re-armed while it is updated */
    ls__suggest_keys(true);
    ls__render();
}

/* Text and layout are separate outcomes: success is only both verified. */
static void ls__fix_result_layout(bool switched) {
    ls_fix_settle_caret(&g.fix);                      /* the layout change must not leave a selection */
    SetTimer(g.tray, LS_TIMER_SETTLE, 150, NULL);
    char msg[64];
    if (switched) snprintf(msg, sizeof msg, "Corrected to %s", ls__lang_label(g.fix.to));
    else snprintf(msg, sizeof msg, "Text corrected; layout not switched");
    ls__show_result(msg, switched);
}

static void ls__fix_after_replace(ls_replace_status st) {
    switch (st) {
    case LS_REPLACE_OK: break;
    case LS_REPLACE_UNVERIFIED: ls__show_result("Not verified - check the text", false); return;
    case LS_REPLACE_TARGET_CHANGED: ls__show_result("Text changed - nothing done", false); return;
    default: ls__show_result("Could not correct here", false); return;
    }
    /* switch the focused app to the target layout, verified like a click */
    int idx = ls_kb_index_of(&g.layouts, g.fix.target_hkl);
    ls_kb_target t = ls_kb_query();
    if (idx < 0) { ls__fix_result_layout(false); return; }
    if (t.valid && t.hkl == g.fix.target_hkl) { ls__fix_result_layout(true); return; }
    g.fix_switching = true;
    ls__request_switch(idx);
    if (!g.pending.active) { g.fix_switching = false; ls__fix_result_layout(false); }
}

static void ls__fix_start(ls_lang target) {
    ls_kb_target t = ls_kb_query();
    if (!t.valid || t.process == g.pid) { ls__show_result("No text field", false); return; }
    ls__clear_notice();
    ls_fix_manual(&g.fix, target, &g.layouts, t.hkl);
    g.fix.previous_hkl = t.hkl;
    if (g.fix.state == LS_FIX_READY) ls__fix_after_replace(ls_fix_apply(&g.fix));
    else if (g.fix.state == LS_FIX_PREVIEW) ls__show_suggestion();
    else ls__show_result(g.fix.reason ? g.fix.reason : "Nothing to correct", false);
}

static void ls__fix_from_segment(int index) {
    if (index < 0 || index >= g.layouts.count) return;
    ls_lang target = ls_fix_layout_lang(&g.layouts.items[index]);
    if (target == LS_LANG_NONE) { ls__show_result("Correction: English and Persian only", false); return; }
    ls__fix_start(target);
}

static void ls__fix_apply_pending(void) {
    if (g.notice.kind != LS_NOTICE_SUGGESTION || g.fix.state != LS_FIX_PREVIEW) return;
    ls_kb_target t = ls_kb_query();
    g.fix.previous_hkl = t.valid ? t.hkl : NULL;
    ls__fix_after_replace(ls_fix_apply(&g.fix));
}

static void ls__fix_dismiss(void) {
    if (g.fix.smart && g.fix.fingerprint) {
        g.dismissed[g.dismissed_next] = g.fix.fingerprint;     /* not shown again for the same text */
        g.dismissed_next = (g.dismissed_next + 1) % 8;
    }
    SecureZeroMemory(&g.fix, sizeof g.fix);
    ls__clear_notice();
}

static void ls__undo(void) {
    HKL back = NULL;
    const char *reason = "";
    bool ok = ls_fix_undo(&back, &reason);
    if (ok && back) {
        int idx = ls_kb_index_of(&g.layouts, back);
        if (idx >= 0) ls__request_switch(idx);
    }
    ls__show_feedback(reason, ok, ok ? LS_FEEDBACK_UNDO : LS_FEEDBACK_WARNING);
}

static bool ls__dismissed(uint32_t fp) {
    for (int i = 0; i < 8; i++) if (fp && g.dismissed[i] == fp) return true;
    return false;
}

/* Smart: after a typing pause, look at the text before the caret. */
static void ls__smart_tick(void) {
    KillTimer(g.tray, LS_TIMER_SMART);
    if (g.prefs.smart == LS_SMART_OFF || !g.want_visible) return;
    if (g.notice.kind == LS_NOTICE_SUGGESTION && !g.fix.smart) return;   /* a manual preview waits for the user */
    ls_kb_target t = ls_kb_query();
    if (!t.valid || t.process == g.pid) return;
    static ls_fix f;
    ls_fix_smart(&f, &g.prefs, &g.layouts, t.hkl);
    if (f.state == LS_FIX_PREVIEW && !ls__dismissed(f.fingerprint)) {
        bool update = g.notice.kind == LS_NOTICE_SUGGESTION;   /* one suggestion, updated in place */
        g.fix = f;
        g.fix.previous_hkl = t.hkl;
        (void)update;
        ls__show_suggestion();
    } else if (g.notice.kind == LS_NOTICE_SUGGESTION && g.fix.smart) {
        SecureZeroMemory(&g.fix, sizeof g.fix);                 /* stale: the text moved on */
        ls__clear_notice();
    }
    SecureZeroMemory(&f, sizeof f);
}

static void CALLBACK ls__on_text_event(HWINEVENTHOOK hook, DWORD event, HWND hwnd, LONG obj, LONG child, DWORD thread, DWORD time) {
    (void)hook; (void)child; (void)thread; (void)time;
    if (event == EVENT_OBJECT_FOCUS) {
        if (g.notice.kind == LS_NOTICE_SUGGESTION && g.fix.smart && hwnd != g.fix.ed.focus) ls__fix_dismiss();
        return;
    }
    if (!(event == EVENT_OBJECT_VALUECHANGE || (event == EVENT_OBJECT_LOCATIONCHANGE && obj == OBJID_CARET))) return;
    /* only the focused control of the foreground window counts */
    HWND fg = GetForegroundWindow();
    GUITHREADINFO gi;
    memset(&gi, 0, sizeof gi);
    gi.cbSize = sizeof gi;
    if (!fg || !GetGUIThreadInfo(GetWindowThreadProcessId(fg, NULL), &gi) || gi.hwndFocus != hwnd) return;
    SetTimer(g.tray, LS_TIMER_SMART, LS_SMART_PAUSE_MS, NULL);       /* debounce: restart the pause */
}

/* Observation exists only while smart correction is on. */
static void ls__smart_apply_mode(void) {
    bool on = g.prefs.smart != LS_SMART_OFF;
    if (on && !g.text_hook) {
        g.text_hook = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_VALUECHANGE, NULL, ls__on_text_event, 0, 0,
                                      WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        g.focus_hook = SetWinEventHook(EVENT_OBJECT_FOCUS, EVENT_OBJECT_FOCUS, NULL, ls__on_text_event, 0, 0,
                                       WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    } else if (!on && g.text_hook) {
        UnhookWinEvent(g.text_hook);
        if (g.focus_hook) UnhookWinEvent(g.focus_hook);
        g.text_hook = g.focus_hook = NULL;
        KillTimer(g.tray, LS_TIMER_SMART);
        if (g.fix.smart) ls__fix_dismiss();
    }
}

/* ---- visibility ---- */

static void ls__set_visible(bool visible) {
    g.want_visible = visible;
    if (visible) {
        ls__refresh_layouts();
        ls__update_monitor(GetForegroundWindow());
        g.last_frame.QuadPart = 0;
        SetTimer(g.tray, LS_TIMER_POLL, LS_POLL_MS, NULL);
        g.pointer_ms = LS_POINTER_FAR_MS;
        SetTimer(g.tray, LS_TIMER_POINTER, g.pointer_ms, NULL);
        ls__sync(false);
        ls__render();
    } else {
        KillTimer(g.tray, LS_TIMER_POLL);
        KillTimer(g.tray, LS_TIMER_ANIM);
        KillTimer(g.tray, LS_TIMER_POINTER);
        g.pointer_ms = 0;
        g.anim_timer = false;
        ls_island_init(&g.island);
        ls_overlay_set_click_through(&g.ov, true);
        g.interactive = false;
        ls_overlay_show(&g.ov, false);
    }
}

static void ls__reload_appearance(void) {
    ls_appearance_read(&g.appearance);
    g.palette = ls_appearance_palette(&g.appearance);
    ls__render();
}

/* ---- window procedures ---- */

static LRESULT CALLBACK ls__overlay_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;                 /* clicks never activate the overlay */
    case WM_ACTIVATE:
        return 0;
    case WM_MOUSEMOVE: {
        if (!g.ov.tracking_mouse) {
            TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, hwnd, 0 };
            if (TrackMouseEvent(&tme)) g.ov.tracking_mouse = true;
        }
        float s = ls__scale();
        cui_input_mouse_move(g.ui, (float)(short)LOWORD(lp) / s, (float)(short)HIWORD(lp) / s);
        ls__render();
        return 0;
    }
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP: {
        float s = ls__scale();
        cui_input_mouse_move(g.ui, (float)(short)LOWORD(lp) / s, (float)(short)HIWORD(lp) / s);
        bool left = msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP;
        cui_input_mouse_button(g.ui, left ? CUI_MOUSE_LEFT : CUI_MOUSE_RIGHT, msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN);
        ls__render();
        return 0;
    }
    case WM_MOUSELEAVE:
        g.ov.tracking_mouse = false;
        cui_input_mouse_leave(g.ui);
        ls__render();
        return 0;
    case WM_DPICHANGED:
        return 0;                             /* sizes come from the monitor's DPI in ls__render */
    case WM_DISPLAYCHANGE:
        ls__update_monitor(GetForegroundWindow());
        ls__render();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void ls__tray_command(int cmd, const wchar_t *app) {
    switch (cmd) {
    case LS_CMD_TOGGLE: ls__set_visible(!g.want_visible); break;
    case LS_CMD_STARTUP: ls_startup_set(!ls_startup_enabled()); break;
    case LS_CMD_SMART_OFF: g.prefs.smart = LS_SMART_OFF; ls_prefs_save(&g.prefs); ls__smart_apply_mode(); break;
    case LS_CMD_SMART_SUGGEST: g.prefs.smart = LS_SMART_SUGGEST; ls_prefs_save(&g.prefs); ls__smart_apply_mode(); break;
    case LS_CMD_SMART_AUTO:
        if (g_auto_gate) { g.prefs.smart = LS_SMART_AUTO; ls_prefs_save(&g.prefs); ls__smart_apply_mode(); }
        break;
    case LS_CMD_PAUSE_APP: if (app && app[0]) { ls_prefs_toggle_excluded(&g.prefs, app); ls_prefs_save(&g.prefs); } break;
    case LS_CMD_EXIT: DestroyWindow(g.tray); break;
    }
}

static void ls__tray_menu(HWND hwnd) {
    wchar_t app[64] = L"";
    if (g.last_app_pid) ls_process_exe(g.last_app_pid, app, 64);
    wchar_t note[96] = L"";
    if (!g.hotkey_fix || !g.hotkey_undo)
        swprintf(note, 96, L"%ls in use by another app", !g.hotkey_fix ? L"Ctrl+Alt+Space" : L"Ctrl+Alt+Backspace");
    ls_tray_state st;
    memset(&st, 0, sizeof st);
    st.overlay_visible = g.want_visible;
    st.startup_enabled = ls_startup_enabled();
    st.smart_mode = (int)g.prefs.smart;
    st.auto_available = g_auto_gate;
    st.app = app;
    st.app_paused = ls_prefs_is_excluded(&g.prefs, app);
    st.note = note;
    ls__tray_command(ls_tray_menu(hwnd, &st), app);
}

static LRESULT CALLBACK ls__tray_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == g.msg_taskbar_created && msg != 0) {
        ls_tray_add(hwnd, g.icon_small);      /* Explorer restarted */
        return 0;
    }
    switch (msg) {
    case LS_WM_TRAY:
        switch (LOWORD(lp)) {
        case NIN_SELECT:
        case NIN_KEYSELECT:
            ls__set_visible(!g.want_visible);
            break;
        case WM_CONTEXTMENU:
            ls__tray_menu(hwnd);
            break;
        }
        return 0;
    case LS_WM_SHOW:
        ls__set_visible(true);
        return 0;
    case WM_TIMER:
        if (wp == LS_TIMER_POLL) {
            if (++g.poll_count % LS_LIST_EVERY == 0 && ls__refresh_layouts()) ls__render();
            ls__sync(false);
        } else if (wp == LS_TIMER_ANIM) {
            ls__render();
        } else if (wp == LS_TIMER_VERIFY) {
            ls__verify_tick();
        } else if (wp == LS_TIMER_SMART) {
            ls__smart_tick();
        } else if (wp == LS_TIMER_NOTICE) {
            ls__clear_notice();
        } else if (wp == LS_TIMER_POINTER) {
            ls__pointer_tick();
        } else if (wp == LS_TIMER_SETTLE) {
            KillTimer(hwnd, LS_TIMER_SETTLE);
            ls_fix_settle_caret(&g.fix);
        } else if (wp == LS_TIMER_EXPIRE) {
            if (g.notice.kind == LS_NOTICE_SUGGESTION) ls__fix_dismiss();
            KillTimer(hwnd, LS_TIMER_EXPIRE);
        }
        return 0;
    case WM_HOTKEY:
        if (wp == LS_HOTKEY_FIX) ls__fix_start(LS_LANG_NONE);
        else if (wp == LS_HOTKEY_UNDO) ls__undo();
        else if (wp == LS_HOTKEY_ISLAND) { if (g.want_visible) { g.open_request = true; ls__render(); } }
        else if (wp == LS_HOTKEY_ACCEPT) { if (g.notice.kind == LS_NOTICE_SUGGESTION) ls__fix_apply_pending(); }
        else if (wp == LS_HOTKEY_DISMISS) { if (g.notice.kind == LS_NOTICE_SUGGESTION) ls__fix_dismiss(); }
        return 0;
    case WM_WTSSESSION_CHANGE:
        if (wp == WTS_SESSION_LOCK) { ls_fix_forget_undo(); if (g.fix.smart) ls__fix_dismiss(); }
        return 0;
    case WM_SETTINGCHANGE:
    case WM_DWMCOLORIZATIONCOLORCHANGED:
    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
        ls__reload_appearance();
        if (msg == WM_SETTINGCHANGE && wp == SPI_SETWORKAREA) { ls__update_monitor(GetForegroundWindow()); ls__render(); }
        return 0;
    case WM_DISPLAYCHANGE:
        ls__update_monitor(GetForegroundWindow());
        ls__render();
        return 0;
    case WM_POWERBROADCAST:
        if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
            ls__refresh_layouts();
            ls__update_monitor(GetForegroundWindow());
            ls__reload_appearance();
            ls__sync(false);
            ls_overlay_raise(&g.ov);
        }
        return TRUE;
    case WM_ENDSESSION:
        if (wp) ls_tray_remove(hwnd);
        return 0;
    case WM_DESTROY:
        ls_tray_remove(hwnd);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void CALLBACK ls__on_foreground(HWINEVENTHOOK hook, DWORD event, HWND hwnd, LONG obj, LONG child,
                                       DWORD thread, DWORD time) {
    (void)hook; (void)event; (void)hwnd; (void)obj; (void)child; (void)thread; (void)time;
    if (!g.want_visible) return;
    DWORD pid = 0;
    HWND fg = GetForegroundWindow();
    if (fg) GetWindowThreadProcessId(fg, &pid);
    if (pid && pid != g.pid) {
        if (g.last_app_pid && pid != g.last_app_pid && g.fix.smart && g.notice.kind == LS_NOTICE_SUGGESTION) ls__fix_dismiss();
        g.last_app_pid = pid;
    }
    ls__sync(true);
    ls_overlay_raise(&g.ov);
}

/* ---- startup ---- */

/* Embedded fonts (RCDATA): Vazirmatn by role and the Hugeicons subset. The
 * data lives in the executable's image, so CUI keeps no copy. */
static const void *ls__resource(int id, DWORD *size) {
    HRSRC r = FindResourceW(g.inst, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10) /* RT_RCDATA */);
    HGLOBAL h = r ? LoadResource(g.inst, r) : NULL;
    *size = r ? SizeofResource(g.inst, r) : 0;
    return h ? LockResource(h) : NULL;
}

static bool ls__load_fonts(void) {
    for (int i = 0; i < LS_TYPE_COUNT; i++) {
        DWORD n = 0;
        const void *d = ls__resource(LS_RES_FONT_FIRST + i, &n);
        if (!d || !n) return false;
        g.fonts[i] = cui_font_load_memory(g.ui, d, n, false);
        if (g.fonts[i] < 0) return false;
        if (i == LS_TYPE_LABEL) g.cap_ratio = ls_font_cap_ratio(d, n);
    }
    DWORD n = 0;
    const void *d = ls__resource(LS_RES_ICONS, &n);
    cui_font icons = d ? cui_font_load_memory(g.ui, d, n, false) : -1;
    if (icons < 0) return false;
    g.font = g.fonts[LS_TYPE_LABEL];
    cui_font_set_role(g.ui, CUI_FONT_BODY, g.fonts[LS_TYPE_BODY]);
    cui_font_set_role(g.ui, CUI_FONT_MEDIUM, g.fonts[LS_TYPE_CONTROL]);
    cui_font_set_role(g.ui, CUI_FONT_DISPLAY, g.fonts[LS_TYPE_HEADING]);
    cui_font_set_role(g.ui, CUI_FONT_ICONS, icons);
    return true;
}

int WINAPI wWinMain(_In_ HINSTANCE inst, _In_opt_ HINSTANCE prev, _In_ PWSTR cmd, _In_ int show) {
    (void)prev; (void)cmd; (void)show;

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);   /* also in the manifest */

    HANDLE mutex = CreateMutexW(NULL, TRUE, LS_MUTEX_NAME);
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(LS_TRAY_CLASS, NULL);
        if (other) PostMessageW(other, LS_WM_SHOW, 0, 0);
        CloseHandle(mutex);
        return 0;
    }

    memset(&g, 0, sizeof g);
    g.inst = inst;
    g.pid = GetCurrentProcessId();
    g.active = -1;
    ls_island_init(&g.island);
    QueryPerformanceFrequency(&g.qpf);

    INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_WIN95_CLASSES };
    InitCommonControlsEx(&icc);

    g.sw = cui_sw_create();
    cui_sw_set_threads(g.sw, 1);             /* the capsule is tiny: no worker threads */
    g.ui = cui_create(&(cui_ctx_desc){ .renderer = cui_sw_iface(g.sw), .no_default_fonts = true });
    if (!g.sw || !g.ui || !ls__load_fonts()) {
        MessageBoxW(NULL, L"CSL could not load its embedded fonts.", L"CSL", MB_ICONERROR);
        return 1;
    }
    ls_interaction_defaults(&g.interaction);

    ls_appearance_init();
    ls_appearance_read(&g.appearance);
    g.palette = ls_appearance_palette(&g.appearance);

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = ls__tray_proc;
    wc.hInstance = inst;
    wc.lpszClassName = LS_TRAY_CLASS;
    RegisterClassExW(&wc);
    g.tray = CreateWindowExW(WS_EX_TOOLWINDOW, LS_TRAY_CLASS, L"LangSwitch", WS_POPUP, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    if (!g.tray || !ls_overlay_create(&g.ov, inst, ls__overlay_proc, NULL)) {
        MessageBoxW(NULL, L"LangSwitch could not create its window.", L"LangSwitch", MB_ICONERROR);
        return 1;
    }

    g.msg_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    LoadIconMetric(inst, MAKEINTRESOURCEW(1), LIM_SMALL, &g.icon_small);
    ls_tray_add(g.tray, g.icon_small);

    g.fg_hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL, ls__on_foreground, 0, 0,
                                WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    ls_prefs_load(&g.prefs);
    if (g.prefs.smart == LS_SMART_AUTO && !g_auto_gate) g.prefs.smart = LS_SMART_SUGGEST;
    ls__smart_apply_mode();
    g.hotkey_fix = RegisterHotKey(g.tray, LS_HOTKEY_FIX, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_SPACE) != 0;
    g.hotkey_undo = RegisterHotKey(g.tray, LS_HOTKEY_UNDO, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_BACK) != 0;
    g.hotkey_island = RegisterHotKey(g.tray, LS_HOTKEY_ISLAND, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'I') != 0;
    WTSRegisterSessionNotification(g.tray, NOTIFY_FOR_THIS_SESSION);

    ls__set_visible(true);

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    /* Cleanup: every handle, timer, hook and graphics resource. */
    if (g.fg_hook) UnhookWinEvent(g.fg_hook);
    if (g.text_hook) UnhookWinEvent(g.text_hook);
    if (g.focus_hook) UnhookWinEvent(g.focus_hook);
    UnregisterHotKey(g.tray, LS_HOTKEY_FIX);
    UnregisterHotKey(g.tray, LS_HOTKEY_UNDO);
    UnregisterHotKey(g.tray, LS_HOTKEY_ISLAND);
    ls__suggest_keys(false);
    WTSUnRegisterSessionNotification(g.tray);
    KillTimer(g.tray, LS_TIMER_POINTER);
    KillTimer(g.tray, LS_TIMER_SMART);
    KillTimer(g.tray, LS_TIMER_NOTICE);
    KillTimer(g.tray, LS_TIMER_EXPIRE);
    ls_fix_forget_undo();
    SecureZeroMemory(&g.fix, sizeof g.fix);
    KillTimer(g.tray, LS_TIMER_POLL);
    KillTimer(g.tray, LS_TIMER_ANIM);
    KillTimer(g.tray, LS_TIMER_VERIFY);
    ls_overlay_destroy(&g.ov);
    if (g.icon_small) DestroyIcon(g.icon_small);
    cui_destroy(g.ui);
    cui_sw_destroy(g.sw);
    ls_appearance_shutdown();
    if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
    return (int)m.wParam;
}
