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
