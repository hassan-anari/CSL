# CSL

## LangSwitch (working name)

A tiny native Windows 11 utility: a floating, translucent capsule at the top-center of the
screen that shows the keyboard layout of the application you are typing in, and switches it
to any enabled layout with one click, without taking keyboard focus.

```
          ╭─────────────────╮
          │  [EN]     FA    │      the active layout sits on the Windows accent color
          ╰─────────────────╯
```

Screen captures of the real `LangSwitch.exe` on the GitHub Actions Windows desktop (100% scale,
English, Persian, US-Dvorak and German enabled, dark theme, default blue accent):

| Idle, EN active | Idle, after Persian was chosen elsewhere | Hover | After clicking EN1 |
|---|---|---|---|
| ![idle](docs/images/app-idle.png) | ![idle FA](docs/images/app-idle-fa.png) | ![hover](docs/images/app-hover.png) | ![after click](docs/images/app-after-click.png) |

- Pure C99, [CUI](https://github.com/yappologistic/CUI) for drawing and interaction, Win32 for
  everything else. No C++, .NET, runtimes, network access, hooks or injected code.
- One portable `LangSwitch.exe`, statically linked against the C runtime. No installer.
- Supported: Windows 11 x64 (Windows 10 1903+ x64 is expected to work but is not tested).

### Download

Every CI run on the `feature/langswitch` branch uploads the artifact **LangSwitch-Windows-x64**
(`LangSwitch.exe`, `README.md`, `LICENSE`, `THIRD_PARTY_NOTICES.md`, `SHA256SUMS.txt`) on the
run's page under *Actions*. GitHub delivers artifacts as a zip, so the download is the portable
package. The executable is **unsigned**: Windows SmartScreen may warn on first start
(*More info > Run anyway*). Check the hash against `SHA256SUMS.txt`.

### Use

- Click a segment to switch the focused application to that layout. The highlight moves only
  after Windows reports the new layout.
- Changes made elsewhere (Alt+Shift, Win+Space, the taskbar indicator, per-app restoring) show
  within about 100 ms.
- Hover a segment for the full layout name (useful when two layouts share a language).
- Tray icon: click to show/hide; right-click for **Show / Hide**, **Start with Windows**, **Exit**.
  Start with Windows is off until you turn it on.

### Build

No local setup is needed: GitHub Actions (`.github/workflows/build.yml`) builds, tests and
packages on `windows-2022`. To build locally you need Visual Studio 2022 (C workload), CMake 3.20+
and Git:

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

CMake fetches CUI at the pinned commit and refuses any other. For an offline build pass
`-DFETCHCONTENT_SOURCE_DIR_CUI=<checkout of that commit>`.

### CUI dependency

| | |
|---|---|
| Upstream | https://github.com/yappologistic/CUI (MIT) |
| Version | v1.5.0, commit `f9597a30d3bba4f7ef3e0f918e31c28bdcd4d2a3`, verified at configure time |
| Built with | `CUI_WITH_APP=OFF`, `CUI_DEFAULT_FONTS=OFF`, `CUI_STB_IMAGE=OFF` (core + software renderer only) |
| Local change | one line, `third_party/patches/cui-sw-clear-alpha.patch`, applied by `cmake/PatchCUI.cmake` |

The change: CUI's software renderer cleared the frame with an opaque background
(`alpha = 255` hard-coded). LangSwitch needs a transparent clear for per-pixel window
transparency, so the clear now keeps the theme background's alpha. With CUI's default opaque
backgrounds the output is identical. This is a candidate for an upstream pull request.

How it is used: one `cui_canvas` is the capsule; CUI reports hover, press and click, measures
and rasterizes the Segoe UI labels (loaded from `%WINDIR%\Fonts`), draws the rounded shapes, and
runs the two springs (`cui_animate_spring`) for the hover fade and the sliding accent pill.
`cui_needs_redraw` decides when another frame is needed; otherwise nothing is drawn.

### How it works

**Window (non-activating, transparent).** CUI's `cui_app` window layer creates normal, activating
windows with an OpenGL or D3D swap chain, which cannot be a per-pixel layered window. LangSwitch
therefore hosts CUI's core in a narrow Win32 window of its own (`src/window.c`): `WS_POPUP` with
`WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST`, no owner, shown with
`SW_SHOWNOACTIVATE`, moved with `SWP_NOACTIVATE`, answering `WM_MOUSEACTIVATE` with
`MA_NOACTIVATE`. Clicking it never activates it, so the application you type in keeps the
foreground and its caret; focus is never "restored" afterwards because it never moves.
`WS_EX_TOOLWINDOW` keeps it off the taskbar and out of Alt+Tab.

**Rendering.** CUI's software renderer draws premultiplied BGRA into a DIB section and
`UpdateLayeredWindow(ULW_ALPHA)` composites it. Pixels outside the capsule have alpha 0, so the
corners are truly transparent, and a rounded window region (`SetWindowRgn`) of the capsule's shape
sends clicks there to the window underneath. The idle/hover opacity (40% to 100%, about 150 ms)
is the blend function's constant alpha, so fading never resizes or moves the window.

**Keyboard layouts (`src/keyboard.c`).**
- Enumeration: `GetKeyboardLayoutList`, in Windows order. Every HKL stays its own segment.
  Labels: language code (`EN`, `FA`); language-region when one language has several regions
  (`EN-US`, `EN-GB`); numbered when language and region repeat (`EN1`, `EN2`). Tooltips carry the
  full name from the locale and the layout's registry display name (read only).
- Detection: `GetForegroundWindow` → `GetWindowThreadProcessId` → `GetGUIThreadInfo` (the thread
  that owns keyboard focus, which may differ from the top-level window's) → `GetKeyboardLayout`
  of that thread. UWP frames are followed to their `CoreWindow`.
- Switching: `WM_INPUTLANGCHANGEREQUEST` posted to the foreground window. The target's own
  `DefWindowProc` activates the layout on its thread, which is the same mechanism the shell's
  language indicator uses. A successful post is not treated as success: LangSwitch re-reads the
  thread's layout every 15 ms for up to 600 ms. If the window has a focused child, one more request
  goes to that child after 150 ms. If the layout never changes, nothing more is sent and the
  capsule keeps showing what Windows reports.
- Synchronization: `EVENT_SYSTEM_FOREGROUND` (out-of-context WinEvent, not a keyboard hook) for
  app switches, plus a 100 ms timer that reads one `GetKeyboardLayout` value, because Windows
  sends no cross-process notification when another application's layout changes. The layout list
  is re-read every second and whenever an unknown HKL appears.

**Accent and appearance (`src/appearance.c`).** `Windows.UI.ViewManagement.UISettings` is
activated through the WinRT ABI from C (`RoActivateInstance` from `combase.dll`, a hand-declared
`IUISettings3` vtable) and `GetColorValue` reads Accent, AccentLight2 and AccentDark1. Like
Windows 11 controls, the pill uses AccentLight2 on dark and AccentDark1 on light. The label is
black or white by WCAG contrast. Changes, including automatic accent from the wallpaper, arrive
as `WM_SETTINGCHANGE` ("ImmersiveColorSet") and `WM_DWMCOLORIZATIONCOLORCHANGED`; everything is
re-read then. Light/dark follows `SystemUsesLightTheme`; high contrast (`SPI_GETHIGHCONTRAST`)
switches to opaque system colors; "Animation effects" off (`SPI_GETCLIENTAREAANIMATION`) makes all
motion snap. If WinRT is unavailable, the DWM colorization color is used.

**Placement.** Per-monitor-v2 DPI aware (manifest). The capsule sits 12 DIP below the top of the
work area of the foreground window's monitor (the primary when there is none or the desktop is
focused), re-placed on foreground, display, work-area, DPI and resume changes. Sizes at 100%:
height 34, two layouts 112 wide, radii 17/13, padding 4, gap 2, Segoe UI Semibold 12.

**Tray and startup (`src/tray.c`).** `Shell_NotifyIcon` (v4), re-added on `TaskbarCreated` after
Explorer restarts, removed on exit. Start with Windows writes a quoted path to
`HKCU\Software\Microsoft\Windows\CurrentVersion\Run\LangSwitch` and deletes it when unticked. A
named mutex (`Local\…`) keeps one instance; a second start asks the first to show and exits.

### Tests

`ctest` runs three suites on the CI runner:

| Suite | What it checks |
|---|---|
| `logic` | Labels (1, 2, 4 layouts, duplicates, unknown), geometry, hit testing, DPI rounding at 100–200%, placement incl. negative coordinates, contrast, startup command quoting |
| `ui` | The real capsule drawn by CUI's software renderer: transparent corners and premultiplied alpha at 5 DPI levels, accent fill, accent change, light/dark, text contrast, hover timing, idle with no redraw and no timer, reduced motion, switch animation, unknown layout, click mapping, 3–4 layouts, high contrast |
| `native` | Real windows and processes: enumeration and labels, US vs. US-Dvorak, layout unload/reload, destroyed targets, switching another process's layout and typing a Persian letter afterwards without refocusing, per-app layouts, a target that rejects requests, overlay styles, hit testing of corners, click without focus loss, startup registry round trip, tray add/remove, and the real `LangSwitch.exe` (startup time, top-center position, single instance, external-change latency, click switching, idle CPU, memory, handles, graceful exit) |

Measured values are printed in the CI log (the `test-evidence` artifact holds the full log, UI
previews and screen captures).

### Measurements

From CI run 46929173726 (GitHub `windows-2022` runner, 4 logical processors, 100% scale), on the
real executable unless noted:

| Metric | Target | Measured |
|---|---|---|
| Executable size | < 1 MB | 388,096 bytes (379 KB), static CRT |
| Runtime dependencies | none | Windows system DLLs only (user32, gdi32, shell32, shcore API set, advapi32, comctl32, dwmapi, kernel32) |
| Startup to visible overlay | < 500 ms | 31 ms |
| Working set (idle) | < 15 MB | 13.55 MB (private 5.25 MB) |
| Idle CPU over 10 s | < 0.1% | 0.0 ms CPU time (0.0000%) |
| External change shown on screen | < 200 ms | 94–125 ms across runs (100 ms poll + one frame) |
| Click to verified switch in target | < 200 ms | 15 ms (from mouse up); 15–16 ms for a direct request |
| Hover fade | ~150 ms | reaches 95% at 133 ms, settled at 300 ms (CUI spring, `ui` test) |
| Accent pill slide | short | settles in ~430 ms (spring tail; visually done much earlier) |
| Handles | | 171 handles, 12 GDI, 9 USER objects |

The runner has "Animation effects" turned off, so in the real-app run the hover and pill changes
snap (reduced motion is respected); the animated timings come from the `ui` suite. Results on a
desktop PC will differ; they were not measured there.
Desktop-dependent tests report **NOT RUN** when the runner's desktop does not allow them; they are
never counted as passed.

### Known limitations

- **TSF-only input profiles.** Enumeration and switching use HKLs. Keyboard layouts and classic
  IMEs (e.g. Japanese, Chinese, Korean) appear and switch, but TSF text services that have no HKL
  of their own, and IME conversion modes, are not shown separately.
- **Elevated applications.** Windows (UIPI) does not let a normal process post messages to an
  administrator window, so LangSwitch cannot switch an elevated app's layout. The request fails or
  is ignored, the capsule keeps showing the real layout, and nothing is retried. Running LangSwitch
  elevated is not supported.
- **Applications that ignore `WM_INPUTLANGCHANGEREQUEST`** (some games and custom frameworks) are
  not switched; the capsule stays truthful.
- **Detection latency** is bounded by the 100 ms poll (Windows offers no cross-process layout
  change event without a hook).
- **No background blur.** Acrylic/Mica blur behind a per-pixel layered window needs undocumented
  APIs (`SetWindowCompositionAttribute`), so the capsule is a real translucent surface without
  blur.
- **Secure desktops** (UAC, lock screen) and exclusive fullscreen apps are not drawn over, by
  design.
- The overlay follows the foreground window's monitor; it does not follow the mouse.

### Manual verification

See [docs/manual-test-checklist.md](docs/manual-test-checklist.md). Interactive scenarios with
real apps (Notepad, VS Code, Terminal, Edge, Telegram), multi-monitor, sleep/resume and Explorer
restart need a real Windows 11 desktop and are **NOT RUN** until someone checks them.

### Privacy

Offline. LangSwitch reads only the foreground window, its focus thread and that thread's keyboard
layout. It does not read keystrokes, text, the clipboard or the screen, and sends nothing anywhere.

### License

MIT, see [LICENSE](LICENSE). Third-party code: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
