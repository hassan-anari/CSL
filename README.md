# CSL

## LangSwitch (working name)

A small native Windows 11 utility: a Dynamic Island-style indicator attached to the top-center
of the screen that shows the keyboard layout of the application you are typing in, switches it
with one click without taking keyboard focus, and corrects English/Persian text typed with the
wrong layout.


Screen captures of the real `LangSwitch.exe` on the GitHub Actions Windows desktop (100% scale,
Segoe UI, default blue accent, dark theme; four layouts enabled):

| Collapsed, EN | Collapsed, FA | Expanded (hover) |
|---|---|---|
| ![collapsed EN](docs/images/app-collapsed-en.png) | ![collapsed FA](docs/images/app-collapsed-fa.png) | ![expanded](docs/images/app-expanded-fa.png) |

| Smart suggestion, one aggregated phrase | Mixed-language preview | Result after Apply |
|---|---|---|
| ![suggestion](docs/images/app-suggestion-aggregated.png) | ![mixed](docs/images/app-suggestion-mixed.png) | ![result](docs/images/app-after-apply.png) |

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

- The island hangs from the top edge of the screen and shows the active language. Hover it to
  expand all layouts; it collapses about 200 ms after the pointer leaves.
- **Left-click** a segment to switch the focused application to that layout. The highlight moves
  only after Windows reports the new layout.
- **Right-click** EN or FA to correct the selected text to English or Persian, then switch to that
  layout. **Ctrl+Alt+Space** does the same for the other language of the selection.
- **Ctrl+Alt+Backspace** undoes the last correction (within 2 minutes, if the corrected text is
  still exactly as written).
- **Smart Correction** (tray menu, off by default): *Suggestions* shows one suggestion in the
  island when what you typed reads as wrong-layout text; nothing changes until you press Apply.
  *Automatic* is locked (see Correction accuracy). *Pause Smart Correction for <app>* turns it off
  for one application.
- Tooltips appear only for layouts whose short labels are ambiguous (EN1, EN2).

### Correction (English and Persian only)

The engine (`src/correct.c`) maps characters by physical key using layout tables generated from
Windows itself (US, United Kingdom, Persian, Persian Standard), checks both readings against an
embedded lexicon (Lilak, SCOWL, FrequencyWords; see docs/linguistic-resources.md), protects URLs,
e-mail addresses, paths, numbers, identifiers, acronyms, technical terms and common Finglish, and
applies conservative Persian normalization (Persian yeh/kaf, ا/آ only when the lexicon
establishes it, ZWNJ after می/نمی for verb forms) to its own output only. Consecutive wrong-layout
words become one segment: one suggestion, one replacement, one undo step.

Where it works: standard Win32 **Edit and RichEdit** controls (including classic Notepad), through
the edit messages Windows marshals across processes: exact selection, one undoable replacement,
verification of the new text and of the text around it. Editors that do not expose those
(Chromium browsers, Telegram, VS Code, Word, terminals) are **not supported yet** and fail closed:
"Not supported in this app", nothing touched. Password and read-only fields are refused before any
text is read. See docs/compatibility-matrix.md.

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

**Island.** Collapsed: 70 x 30 DIP, active language on an accent pill, lower corners radius 20.
Expanded: 162 x 46 DIP for two layouts (padding 7, segments 32 high, radius 16, container
radius 23), wider for more. Segoe UI Semibold 14. A CUI spring drives the 220 ms expansion and
the accent pill; an explicit state machine (`ls_island_step`) handles the collapse delay,
re-entry during collapse and the correction states.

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
sends clicks there to the window underneath. The window is sized for the largest state; the island
animates inside it (width from the center, height from the top) and the window region is set to
the island's exact shape every frame, so the region, the drawn pixels and the hit test always
agree and no invisible rectangle takes the mouse.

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

`ctest` on the CI runner (Windows) runs:

| Suite | What it checks |
|---|---|
| `logic` | labels, expanded and collapsed geometry, hit testing, DPI rounding 100-200%, top-edge placement incl. negative coordinates, the island state machine (delay, re-entry, hidden, correction states), contrast, startup command |
| `ui` | the real island drawn by CUI's software renderer at 5 DPI levels: transparent corners, nothing drawn outside the window region in any animation frame, centering, expansion timing, collapse delay, re-entry, idle with no timers, accent, light/dark, high contrast, reduced motion, clicks and right-clicks, suggestion and result surfaces, shaped Persian (joining, ZWNJ) |
| `correct` | layout tables, mapping in both directions and all four layouts, Unicode, lexicon, normalization, protected patterns, every example of the specification, manual and smart decisions |
| `native` | real processes and windows: everything from Phase 1, plus manual correction (single word, multi-line, mixed, reverse direction), refusals (empty, unchanged text, changed selection, changed text, focus change, password, read-only), smart suggestion and stale-span refusal, Instant Undo, and the real `LangSwitch.exe`: shortcut correction, undo, typed smart suggestion applied with one click, preview dismissed, classic Notepad, memory and CPU with smart correction on |
| `keymap_dump` | regenerates the layout tables from Windows (data tool) |
| `accuracy_dev`, `accuracy_test` | the independent accuracy evaluation (docs/accuracy-report.md) |

### Correction accuracy

On the held-out Tatoeba test split (14,794 valid and 14,769 wrong-layout examples, both
directions, four layout pairs): Suggestion Only proposed a change on **1** valid example
(0.0068%, 95% CI up to 0.038%) and correctly proposed the intended text for **94.5%** of
wrong-layout examples; 5.0% of proposals were not exactly the intended text. The high-confidence
subset reached 95.4% precision and 57.6% coverage, short of the 99.9% / 90% gate, so **Automatic
correction remains locked**. Details and method: docs/accuracy-report.md.

### Measurements

See the pull request for the measured values of the final CI run (size, memory, CPU, latency).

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
- **Correction editors.** Only Win32 Edit/RichEdit controls; no UI Automation adapter yet
  (Chromium, Telegram, VS Code, Word unsupported, fail closed). Win11 Notepad's RichEditD2DPT is
  allow-listed but untested.
- **Smart observation** relies on the control's out-of-context WinEvents (value and caret
  changes); controls that do not send them get no suggestions.
- **Automatic correction** is locked: it did not pass its accuracy gate.
- **Executable size** grew past the Phase 1 target of 1 MB because the 1.85 MB lexicon is
  embedded (resource, mapped on demand).

### Manual verification

See [docs/manual-test-checklist.md](docs/manual-test-checklist.md). Interactive scenarios with
real apps (Notepad, VS Code, Terminal, Edge, Telegram), multi-monitor, sleep/resume and Explorer
restart need a real Windows 11 desktop and are **NOT RUN** until someone checks them.

### Privacy

Offline: no network, telemetry, cloud or AI services. Since the correction features, LangSwitch can
read text, within these limits:

- **Manual correction** (only when you ask): the selected text of the focused control and the
  lines it sits on, once.
- **Smart correction** (only when you turn it on): after a typing pause, at most 256 characters
  before the caret on the caret's line, in eligible controls only. Off means no observation hooks
  are installed at all.
- Never: password fields, read-only or unknown controls, keystroke recording (no keyboard hooks),
  the clipboard, screen capture or OCR, other processes' memory.
- Text is kept only in memory: the current transaction, and the last correction for undo (120 s,
  cleared on session lock). Nothing is written to disk or logs. Preferences store only the mode and
  paused application names (HKCU\Software\LangSwitch).

### License

MIT, see [LICENSE](LICENSE). Third-party code: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
