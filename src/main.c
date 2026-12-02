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

static ls_view ls__view(void) {
    ls_view v;
    memset(&v, 0, sizeof v);
    v.count = g.layouts.count;
    for (int i = 0; i < v.count; i++) v.labels[i] = g.layouts.items[i].label;
    v.active = g.active;
    v.font = g.font;
    v.palette = g.palette;
    return v;
}

static void ls__request_switch(int index);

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
    }
    ls__sync(false);   /* the indicator follows Windows either way */
}

/* ---- visibility ---- */

static void ls__set_visible(bool visible) {
    g.want_visible = visible;
    if (visible) {
        ls__refresh_layouts();
        ls__update_monitor(GetForegroundWindow());
        g.last_frame.QuadPart = 0;
        SetTimer(g.tray, LS_TIMER_POLL, LS_POLL_MS, NULL);
        ls__sync(false);
        ls__render();
    } else {
        KillTimer(g.tray, LS_TIMER_POLL);
        KillTimer(g.tray, LS_TIMER_ANIM);
        g.anim_timer = false;
        ls_island_init(&g.island);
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

static void ls__tray_command(int cmd) {
    switch (cmd) {
    case LS_CMD_TOGGLE: ls__set_visible(!g.want_visible); break;
    case LS_CMD_STARTUP: ls_startup_set(!ls_startup_enabled()); break;
    case LS_CMD_EXIT: DestroyWindow(g.tray); break;
    }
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
            ls__tray_command(ls_tray_menu(hwnd, g.want_visible, ls_startup_enabled()));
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
        }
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
    ls__sync(true);
    ls_overlay_raise(&g.ov);
}

/* ---- startup ---- */

static cui_font ls__load_font(void) {
    static const wchar_t *files[] = { L"seguisb.ttf", L"segoeui.ttf", L"arial.ttf" };
    wchar_t dir[MAX_PATH];
    UINT n = GetWindowsDirectoryW(dir, MAX_PATH);
    if (n == 0 || n >= MAX_PATH - 32) return -1;
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        wchar_t wpath[MAX_PATH];
        char path[MAX_PATH * 3];
        swprintf(wpath, MAX_PATH, L"%s\\Fonts\\%s", dir, files[i]);
        if (!WideCharToMultiByte(CP_UTF8, 0, wpath, -1, path, (int)sizeof path, NULL, NULL)) continue;
        cui_font f = cui_font_load_file(g.ui, path);
        if (f >= 0) return f;
    }
    return -1;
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
    g.font = g.ui ? ls__load_font() : -1;
    if (!g.sw || !g.ui || g.font < 0) {
        MessageBoxW(NULL, L"LangSwitch could not load the Segoe UI font.", L"LangSwitch", MB_ICONERROR);
        return 1;
    }
    cui_font_set_role(g.ui, CUI_FONT_BODY, g.font);
    cui_font_set_role(g.ui, CUI_FONT_MEDIUM, g.font);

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

    ls__set_visible(true);

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    /* Cleanup: every handle, timer, hook and graphics resource. */
    if (g.fg_hook) UnhookWinEvent(g.fg_hook);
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
