# Fix pipeline

Made 2026-12-25 from the user's problem list plus a code review. Fixes are done **one at a time**: fix, build,
install, user tries it, user says next. On 2026-12-25 the user asked for all remaining steps in one run, each verified
before the next. Those steps are ticked as **checked with a stand-in tablet**: a program on the laptop that plays the
tablet's part over the same connections. The tablet was plugged in at the end, and steps 4 (quitting Limitless), 7, 10,
12, 15 and the switch between modes were checked again on it. The user still has to try all of them.

Cause labels: **Found** = seen in the code or measured. **Likely** = strong suspect, still to be proven.
**Unknown** = must be reproduced first. Progress is noted on each step.

## What the user chose

| Topic | Choice |
|---|---|
| Touch during a fullscreen game | Touch keeps working on the tablet, and never interrupts the laptop |
| Tablet disconnects | Its windows are minimized onto the laptop, and stay there after reconnecting |
| USB2 mode | Plain screen only: picture, touch and mouse. No Island, music visuals or stats |
| Stream profiles | Two modes: **Smooth** (sharp, 120 fps) and **Light** (same as USB2 mode) |
| Shortcuts | Keep only `Ctrl+[`, `Ctrl+]` and `[` + `]`. Remove the rest and their features |
| Extras in use | Music visuals, tablet as webcam, sound on tablet |
| Pace | First: stop after every fix. Later: all remaining steps in one run |

## Part 0: Safety

- [x] **0. Save the current state.** Committed on branch `fix-pipeline` (`1d0a667`), 2026-12-25.

## Part 1: Daily annoyances

- [x] **1. Touching the tablet acts on the laptop.** *Found and fixed 2026-12-25.*
  The tablet sits left of the laptop, so its positions are negative. Windows measures injected touches from the
  top-left of all screens combined, so every tablet touch landed on the laptop's right edge.
  `makeSyntheticTouchEx` now converts the position. Taps, drags and a long-press sent from the tablet all landed in the
  right place, and the user confirmed that touch works. Not tested: the tablet set to the right.
  The laptop pointer hides after a touch, which is normal Windows behaviour. **The user prefers it that way; do not
  restore it.** A version that did was tried and removed.

- [x] **1b. Swiping does not feel fluid.** *Found and fixed 2026-12-25; the user confirmed it.*
  Limitless sent each finger lift with contradictory flags, so Windows ignored it and gave up on the finger 500 ms
  later. Swipes never glided, taps reached older apps late, and double taps failed. A finger that stayed still during a
  pinch was also cancelled. Simulated swipes now glide; pinch with real fingers is not tested.
  *Try:* flick a long page, stop it with a tap, pinch, and hold a finger still in the middle of a scroll.

- [x] **2. Taskbar click pulls a laptop app onto the tablet.** *Removed 2026-12-25; approved by the user.*
  Leftover feature, still running: the `tbPending` logic in `cursorSenderThread`, `armTabletTaskbarFromTouch`,
  `moveWindowToTabletTaskbar`, `finalizeTaskbarMove` and `moveTaskbarWindowAsync`. Fix: delete all of it.
  Windows then opens and minimizes each app on the screen it already lives on. Keep `isTaskbarAppCandidate`, used elsewhere.
  *Try:* click one laptop app and one tablet app from both taskbars.

- [x] **3. Scrolling on the tablet also scrolls the laptop.** *Checked with a stand-in tablet 2026-12-25; waiting for the user.*
  It no longer happens after step 1. Wheel and finger scrolling over the tablet moved only the tablet window; the wheel
  over the laptop moved only the laptop window.
  *Try:* mouse wheel and finger scroll on the tablet with a long page open on both screens.

- [x] **4. Windows get stranded when the tablet disconnects.** *Shutdown case failed for the user; reworked 2026-12-26 and checked with a stand-in tablet; waiting for the user.*
  The tablet's virtual screen is now switched off whenever no tablet is connected, so nothing can open there.
  `rescueTabletWindows` minimizes tablet windows onto the laptop when the tablet stays away, the user disconnects or
  Limitless exits. A short cable glitch moves nothing. The windows stay on the laptop after reconnecting. An unexpected
  loss also releases the mouse lock.
  *Try:* unplug, close the tablet app, and quit Limitless, each with a maximized and a normal window.

- [x] **5. Tablet screen never times out.** *Set 2026-12-25; the 10-minute wait itself is not timed.*
  Timeout is set to maximum and "stay awake while charging" is on. Fix: timeout to 10 minutes and stay-awake off, both
  on `dd5697a0` only. The app already asks to stay awake while it is on screen; confirm that is enough.
  *Try:* leave the home screen for 10 minutes, then Limitless for longer than 10.

- [x] **6. Remove unwanted shortcuts.** *Removed 2026-12-25; approved by the user.*
  Keep `Ctrl+[`, `Ctrl+]` and `[` + `]`, with the screens they lock today. Remove `Ctrl+Alt+L`, the Island shortcut and
  its Keybind mode. The Island then opens by hover or touch. No "move window to other screen" shortcut
  remains in the code; the leftover the user noticed is step 2. This also cures the overlapping rows and message in Settings.
  *Try:* each kept shortcut, and that the removed ones do nothing.

- [ ] **7. Touching or clicking the tablet minimizes a fullscreen game.** *Mouse half added 2026-12-25; running since 23:55; waiting for the user.*
  While a fullscreen app is in front on the laptop, the touched tablet window is marked "do not activate" for the length of
  the touch. Taps, swipes and long presses reached the tablet window; the stand-in game kept focus and saw no input.
  Three- and four-finger gestures and two-finger taps are ignored during a game, because they press laptop keys or mouse buttons.
  The user still saw it with Genshin Impact: the log had no touches, so those presses were mouse clicks, which were not covered.
  The tablet window under the mouse is now marked the same way while a fullscreen app is in front on the laptop.
  **Limit:** a click no longer moves the keyboard to a tablet app during a game; use Alt+Tab for that, which may minimize the game.
  A fullscreen app that stays open without focus (borderless) is left alone, so the tablet works normally beside it (2026-12-26).
  Beside a game that minimizes itself, taps on tablet taskbar buttons show, hide or start the app without taking focus (2026-12-26).
  **Limit:** Start, Search, the tray and the desktop do nothing on the tablet during such a game, as they need the focus.
  Checked with tablet taps beside the real Genshin Impact: 7 of 7 on the final build kept it open.
  *Try:* real games in fullscreen and borderless, tapping a browser, Discord and Spotify.

- [x] **8. Two cursors or a cursor trail.** *Checked with a stand-in tablet 2026-12-25; waiting for the user.*
  The tablet now draws its pointer only when Windows reports that the pointer is not already in the picture. Six cases
  (normal, drag, resize, text, small and large custom pointers) each showed exactly one pointer.
  *Try:* drag windows, resize, hover text and links, and use an app with its own cursor.

## Part 2: Lag, modes and resources

- [x] **9. Find out why games lag.** *Checked with a stand-in tablet 2026-12-25; waiting for the user.*
  Limitless is not what slows a game on the laptop: 92.1 fps with it, 91.9 without; processor-heavy 33.2 against 33.5.
  The same test on the tablet screen ran at about 69-71 fps, because each frame is copied from the NVIDIA chip to the
  Intel chip and paced by Windows. Limitless cannot remove that. Measured with a test program, not a real game.
  **Wallpaper Engine is the biggest drag on the tablet screen:** it used 70% of the Intel chip. A full-screen moving picture
  reached the tablet at about 65 fps with it playing and about 95 fps with it paused.
  *Try:* the same game with Limitless open and closed.

- [x] **10. Make USB2 mode a plain screen.** *Checked with a stand-in tablet 2026-12-25; waiting for the user.*
  This is now Light mode: 1920x1200 at 60 fps with picture, touch and mouse. The Island, music visuals, stats and album art
  are off. Sound and webcam start only if the user starts them. The Back gesture opens the controls.
  *Try:* unplug the charger and use the tablet normally.

- [x] **11. Replace three profiles with two that work.** *Checked with a stand-in tablet 2026-12-25; waiting for the user.*
  **Smooth** is 1920x1200 at 120 fps; **Light** is step 10's mode, also on the charger. Buttons are in the Limitless window
  and on the tablet. Battery always uses Light, and Smooth returns on the charger unless Light was chosen.
  *Try:* switch both ways while moving a window.

- [x] **12. Keep Smooth mode smooth under load.** *Checked with a stand-in tablet 2026-12-25; waiting for the user.*
  On a weak link the picture softens instead of skipping frames. On a link limited to 30 Mbps it went from 28 fps to
  105-118 fps. Sharpness returns within about 30-45 s once the link recovers. On the real tablet the first version sank to
  10 Mbps for no gain, so a lower level is now kept only if it clearly reduces late frames.

- [x] **13. Mouse stutter while connecting or switching.** *Checked with a stand-in tablet 2026-12-25; waiting for the user.*
  The Island's mouse hook has its own thread. With the Island open, the longest mouse freeze fell from about 200 ms to
  about 30 ms when switching modes, and from 83 ms to 2 ms when reconnecting. Windows itself adds one pause of up to
  66 ms when the screen changes between 120 and 60 Hz.

## Part 3: Other bugs found in review

- [x] **14. Small reliability fixes** (done as one batch 2026-12-25; a, f and i tested, see `PROGRESS.md` for the rest):
  - [x] a. Tablet can stay black after a disconnect during Screen Off: state is cleared before it is checked. *Found.*
  - [x] b. Laptop webcams may not return after a crash when there are two or more: their saved names get merged. *Found.*
  - [x] c. A failed sound capture releases the same object twice and can crash. *Found.*
  - [x] d. Video may not return after the lock screen or an admin prompt. *Unknown, seen failing in the log.*
  - [x] e. While unplugged, it retries every 4 seconds forever: over 7,000 failures logged. Slow the retries down. *Found.*
  - [x] f. Immersive button does nothing: the laptop has no handler for it. Make it work, or remove it. *Found; ask the user.*
  - [x] g. Island mixer cannot be closed if music starts while it is open. *Found.*
  - [x] h. Music bars fake movement when there is no sound data. Rest them flat. *Found.*
  - [x] i. Scrolling the Island brightness goes to 0%; everywhere else stops at 5%. *Found.*
  - [x] j. "Reset defaults" deletes custom Island images without asking. *Found.*
  - [x] k. Webcam shows purple instead of black before the first picture in some apps. *Found.*
  - [x] l. One touch setup failure disables native touch until restart. Retry instead. *Found.*
  - [x] m. Double-tapping an older app gave one click. *Fixed by step 1b; simulated double taps now register.*

## Part 4: Cleanup and speed

Every step here must leave behaviour unchanged, checked against step 9's numbers.

- [x] **15. Cut background work.** *Checked with a stand-in tablet 2026-12-25; waiting for the user.*
  A still picture now costs 2.5% of one processor core instead of 7.9%. The idle Island redraws about 30 times a second
  instead of 120 (confirmed on the tablet). The claim that the mixer's name cache never works was wrong.
- [x] **16. Remove weather and temperature code.** *Checked with a stand-in tablet 2026-12-25; waiting for the user.*
  No tile showed it any more, but the laptop still fetched it each time the Island opened, including from a weather site.
- [x] **17. Remove dead code.** *Checked with a stand-in tablet 2026-12-25; waiting for the user.*
  Removed: the NVIDIA streaming route, the software encoder, the old touch engine and unused leftovers. **Intel is now the
  only encoder.** The old code is still in git. `limitless.cpp` went from about 15,000 to 12,900 lines.
- [x] **18. Split `limitless.cpp`.** *Checked with a stand-in tablet 2026-12-25; waiting for the user.*
  It is now about 1,000 lines plus 19 parts in `windows/src/app/host/`. Text was moved, not rewritten; the compiled machine
  code was identical before and after.
- [x] **19. Bring the documents up to date.** *Done 2026-12-25.*
  Includes the wrong "no internet" claim in `SECURITY.md`.

## Checks after every step

1. Build Windows and Android with the commands in `AGENTS.md`; install only on `dd5697a0`.
2. Check the step's own *Try* line, then touch, mouse, sound and reconnect.
3. Read `%TEMP%\limitless_launch.log` for new errors.
4. Record the result in `PROGRESS.md`. Tick the box only after the user has tried it.

Main files: `windows/src/app/limitless.cpp` and its parts in `windows/src/app/host/`, and `MainActivity.kt`, `net/ControlChannel.kt`, `ui/IslandView.kt`,
`ui/DitherMusicHero.kt` and `ui/DashboardView.kt` under `android/app/src/main/java/dev/limitless/app/`.
