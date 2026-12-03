# Manual verification checklist (Windows 11)

Status values: **PASS**, **FAIL**, **NOT RUN**, **UNSUPPORTED**. A row is marked PASS only
after a person ran it on a real Windows 11 desktop and saw the expected result. Rows that the
automated native tests cover on the CI runner say so in the notes; they are still NOT RUN
here until checked by hand on a real machine.

Setup: Windows 11 x64, English (US) and Persian keyboards installed (Settings > Time &
language > Language & region), LangSwitch.exe started from any folder.

| # | Scenario | Steps | Expected | Status |
|---|---|---|---|---|
| 1 | Notepad | Type in Notepad, click FA, keep typing | Persian letters appear without clicking Notepad; FA highlighted | NOT RUN |
| 2 | Visual Studio Code | Same in an editor tab | Same as 1 | NOT RUN |
| 3 | Windows Terminal | Same at a prompt | Same as 1 | NOT RUN |
| 4 | Microsoft Edge or Chrome | Same in the address bar and in a page text box | Same as 1 | NOT RUN |
| 5 | Telegram Desktop | Same in a chat box | Same as 1 | NOT RUN |
| 6 | Alt+Shift / Win+Space / taskbar indicator | Change language outside LangSwitch | Capsule follows within ~200 ms | NOT RUN |
| 7 | Switching apps | Alt+Tab between two apps on different layouts (with "different input method for each app window" on) | Capsule shows each app's own layout | NOT RUN |
| 8 | Accent color | Settings > Personalization > Colors: pick another accent; then "Automatic" with a new wallpaper | Active segment recolors without restart | NOT RUN |
| 9 | Light / dark | Switch Windows mode | Capsule surface and text follow | NOT RUN |
| 10 | High contrast | Turn on a contrast theme | Opaque capsule in contrast colors | NOT RUN |
| 11 | Animation effects off | Settings > Accessibility > Visual effects | Hover and switch changes snap | NOT RUN |
| 12 | Three or more languages | Add German, then remove it | Capsule widens/narrows and stays centered | NOT RUN |
| 13 | Two layouts of one language | Add US-Dvorak | Two distinct labels (EN1, EN2) with tooltips naming each | NOT RUN |
| 14 | Multi-monitor, mixed DPI | Move the focused app between a 100% and a 150% monitor | Capsule moves to that monitor's top-center at the right size | NOT RUN |
| 15 | Monitor left of/above primary | Arrange a monitor at negative coordinates | Correct top-center position | NOT RUN |
| 16 | Resolution change, plug/unplug | Change resolution; disconnect a monitor | Capsule re-centers on a valid monitor | NOT RUN |
| 17 | Sleep and resume | Sleep, wake, sign in | Capsule visible, correct layout | NOT RUN |
| 18 | Explorer restart | Task Manager > restart Windows Explorer | Tray icon comes back | NOT RUN |
| 19 | Tray menu | Hide, Show, Start with Windows on/off, Exit | Works; startup entry added/removed; icon removed on exit | NOT RUN |
| 20 | Second instance | Start the exe again | No second capsule; the first one shows | NOT RUN |
| 21 | Elevated app | Run Notepad as administrator, click FA | Switch is refused by Windows (UIPI); capsule keeps the real layout, no false highlight | NOT RUN |
| 22 | Focus | Click segments repeatedly while typing | Focus never leaves the app | NOT RUN |
| 23 | Fullscreen game / UAC / lock screen | Open each | No attempt to draw over secure desktops | NOT RUN |

## Dynamic Island and correction (Phases 01-03)

| # | Scenario | Steps | Expected | Status |
|---|---|---|---|---|
| 24 | Collapsed island | Pointer away from the top | Only the active language, attached to the top edge, readable on bright and dark wallpapers | NOT RUN |
| 25 | Expand / collapse | Hover, leave, re-enter quickly | Smooth expansion; collapses ~200 ms after leaving; re-entry reverses without a jump | NOT RUN |
| 26 | No input-blocking area | Click just left/right/below the collapsed island | Clicks reach the window underneath | NOT RUN |
| 27 | Right-click correction (Notepad, Win11) | Type `sghl lk` on English, select, right-click FA | Text becomes سلام من, layout FA, focus stays | NOT RUN |
| 28 | Ctrl+Alt+Space | Select wrong-layout text, press the shortcut | Corrected to the other language; layout switched | NOT RUN |
| 29 | Ctrl+Alt+Backspace | Right after 28 | Original text and layout back | NOT RUN |
| 30 | Smart suggestion | Settings > Correction > Suggestions Only; in Notepad type `sghl lk nhvl thvsd ld k,dsl ` | One suggestion in the island; text untouched until Apply; one undo step | NOT RUN |
| 31 | Dismiss | Dismiss a suggestion, keep typing | The same text is not suggested again | NOT RUN |
| 32 | Unsupported editors | Shortcut in Edge, Telegram, VS Code, Word | "Not supported in this app"; nothing changes | NOT RUN |
| 33 | Password field | Shortcut in a password box | Refused; nothing read | NOT RUN |
| 34 | Exclude an app | Settings > Applications > Exclude (with Notepad in front before opening settings) | No suggestions in Notepad; others unaffected | NOT RUN |
| 35 | Shortcut conflict | Another app owns Ctrl+Alt+Space | Settings > Shortcuts shows the shortcut is in use; right-click still works | NOT RUN |
| 36 | Typing after EN->FA | Notepad: type `hello sghl`, select `sghl`, Ctrl+Alt+Space, keep typing Persian `lk` | `hello سلام من`: one space, nothing overwritten, caret at the end | NOT RUN |
| 37 | Typing after FA->EN | Type Persian-layout `hello` as `اثممخ`, correct, keep typing ` world` in English | `hello world`; no merged words | NOT RUN |
| 38 | Persian RTL caret | In Win11 Notepad, Persian sentence, correct a word in the middle | Caret right after the corrected word; next letters go there | NOT RUN |
| 39 | Undo with separator | Ctrl+Alt+Backspace right after 36 | Original text, no extra space, caret back | NOT RUN |
| 40 | Idle island | Look at the top of the screen | Small 68x26 island, active language only, translucent | NOT RUN |
| 41 | Browser tabs under the island | Maximize Edge or Chrome; click, middle-click (close) and drag a tab that lies under the idle island | Each action reaches the browser exactly once; the island does not open | NOT RUN |
| 42 | Title bar under the island | Drag a maximized window's title bar starting under the island | The window drags; the island stays idle | NOT RUN |
| 43 | Quick pass | Move the pointer across the island without stopping | The island does not open | NOT RUN |
| 44 | Deliberate hover | Rest the pointer on the island about half a second | It opens (208x46 for two layouts) with the settings button; layouts switch on click | NOT RUN |
| 45 | Leave | Move away from the open island | Clicks pass through at once; it collapses after about 250 ms | NOT RUN |
| 46 | Activation methods | Settings > Behavior: try Instant, Alt + Hover, Keyboard Shortcut Only (Ctrl+Alt+I) | Each behaves as described on the page | NOT RUN |
| 47 | Label centering | Compare EN and FA in idle and open islands at 100%, 150%, 200% | Labels optically centered in their pills | NOT RUN |
| 48 | Settings window | Click the settings button on the open island; press Ctrl+Alt+O | One window opens, comes forward again on repeat, closing it keeps CSL running | NOT RUN |
| 49 | Appearance live | Change scale, opacities, theme and position | Preview and the real island update at once; position Top Left/Center/Right correct on each monitor | NOT RUN |
| 50 | Shortcut editor | Record a new manual correction shortcut; try Ctrl+C and an in-use combination | Valid one works at once; invalid or in-use ones are refused with a message and the old one keeps working | NOT RUN |
| 51 | Persistence | Change settings, exit from the tray, start again | Everything restored; `%LOCALAPPDATA%\CSL\settings.ini` holds no text | NOT RUN |
| 52 | Reset | Settings > General > Reset, confirm | Defaults back, Start with Windows off, keyboards and Windows settings untouched | NOT RUN |
| 53 | Quiet Mode | Pause for 15 minutes | No suggestions; switching and manual correction work; resumes by itself | NOT RUN |
| 54 | Hidden island | Ctrl+Alt+H | Island hidden, suggestions paused; Ctrl+Alt+O still opens settings; Ctrl+Alt+H shows it again | NOT RUN |
| 55 | Tray | Right-click the tray icon | Only Show/Hide Dynamic Island and Exit | NOT RUN |
| 56 | DPI and monitors | 100-200% scaling, two monitors, negative coordinates, plug/unplug | Island and settings window crisp and placed inside the work area | NOT RUN |
