# Architecture

One process, one UI thread, one message loop. No hooks into other processes,
no injection, no network. Modules by responsibility:

| Concern | Module | Notes |
|---|---|---|
| UI state | `src/logic.c` (`ls_island_step`) | explicit state machine: HIDDEN, COLLAPSED, EXPANDING, EXPANDED, COLLAPSING, CORRECTION_SUGGESTION, CORRECTION_RESULT; 200 ms collapse delay |
| Drawing and interaction | `src/ui.c` | CUI canvas; springs for expansion, accent pill and correction surface; shaped Persian through CUI's `CUI_TEXT_SHAPING`; reports the island shape every frame |
| Native window | `src/window.c` | layered, non-activating, topmost tool window; per-pixel alpha with `UpdateLayeredWindow`; window region = the island shape (so drawing, hit testing and input agree during animation) |
| Keyboard layouts | `src/keyboard.c` | enumeration, detection on the foreground focus thread, `WM_INPUTLANGCHANGEREQUEST`, verification |
| Linguistic correction | `src/keymap.c`, `src/lexicon.c`, `src/correct.c` | pure C, no Windows: verified layout tables, compact lexicon, normalization, protected patterns, segments, decision classes |
| Editor eligibility and access | `src/editor.c` | capability model; Win32 Edit/RichEdit adapter (selection by lines, undoable replacement, verification); unknown controls fail closed |
| Text observation | `src/main.c` (`ls__on_text_event`) | only while smart correction is on: out-of-context WinEvents for value and caret changes of the focused control, 700 ms typing pause; then a bounded read of the caret line (256 characters) |
| Replacement and undo | `src/fixer.c` | bounded transactions; text and layout outcomes reported separately; one-step Instant Undo kept in memory for 120 s |
| Preferences | `src/prefs.c` | HKCU\Software\LangSwitch: SmartMode, PausedApps (executable names); never text |
| Tray | `src/tray.c` | Show/Hide, Start with Windows, Smart Correction (Off / Suggestions / Automatic, locked), Pause for current app, Exit |

Data flow of a correction: shortcut (RegisterHotKey) or right-click on a
segment -> `ls_fix_manual` probes the focused control (password, read-only,
class) before reading anything -> reads only the lines holding the selection ->
`ls_correct` -> clear result: apply / unclear: preview in the island -> apply
re-checks window, control, selection and text, replaces once with
`EM_REPLACESEL(TRUE)`, verifies the new text and the untouched surroundings ->
`WM_INPUTLANGCHANGEREQUEST` to the target layout, verified separately -> result
surface.
