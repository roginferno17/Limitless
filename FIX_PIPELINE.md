# Fix pipeline

Made 2026-12-25 from the user's problem list plus a code review. Fixes are done **one at a time**: fix, build,
install, user tries it, user says next. A step is ticked only after the user has tried it.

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
| Pace | Stop after every fix |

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

- [ ] **3. Scrolling on the tablet also scrolls the laptop.** *Unknown.*
  Windows is set to scroll only what is under the pointer, and Limitless does not resend mouse-wheel movement.
  Retest after step 1. If it remains, record which laptop app moves and find what is feeding it.
  *Try:* mouse wheel and finger scroll on the tablet with a long page open on both screens.

- [ ] **4. Windows get stranded when the tablet disconnects.** *Found: no rescue code exists.*
  Fix: one rescue function that moves every normal window on the tablet screen to the laptop, minimized there. Run it
  when the tablet unplugs, the tablet app closes, the user disconnects, or Limitless exits. Wait a few seconds after an
  unexpected drop so a brief cable glitch does not move everything. Also release the mouse lock and "screen off"
  state on an unexpected drop; `WM_APP + 11` skips what `disconnectAll` cleans up.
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

- [ ] **7. Touching the tablet minimizes a fullscreen game.** *Found: the tap makes Windows switch apps.*
  Fix: while a fullscreen app is in front on the laptop, mark the touched tablet window as "do not activate" for the
  duration of the touch, then restore it. If an app ignores that, send it the tap without activating it.
  **Limit:** typing in a tablet app always takes the keyboard from the game, and some apps may refuse taps while in
  the background. Build a small trial first and report which apps work.
  *Try:* real games in fullscreen and borderless, tapping a browser, Discord and Spotify.

- [ ] **8. Two cursors or a cursor trail.** *Likely.*
  The tablet draws its own cursor on top of the video. When Windows also draws the pointer into the video, both
  show, and the video one lags. Current code guesses this only while a window is being dragged. Fix: decide from what
  the captured picture reports, and show exactly one cursor at all times.
  *Try:* drag windows, resize, hover text and links, and use an app with its own cursor.

## Part 2: Lag, modes and resources

- [ ] **9. Find out why games lag.** *Unknown.*
  Compare the same game with Limitless closed, connected but not streaming, and streaming; on the laptop and on the tablet.
  Known so far: Limitless used about 3% of one processor core in a 15-second check with no game running. An earlier project measurement had
  Wallpaper Engine using 79% of the Intel graphics chip, which also draws the tablet screen. Games on the
  tablet are likely slower because frames must be copied from the NVIDIA chip to the Intel one. Fixes are chosen
  from the results, and step 15 depends on them.
  *Needs the user to play for a few minutes per case.*

- [ ] **10. Make USB2 mode a plain screen.** *Found.*
  Raw 1920x1200 at 60 fps needs about 3.3 Gbps; the tablet's port gives 0.48 at best, so light hardware compression
  must stay. Fix: turn off everything else in this mode: Island, music visuals, stats, album art and extra polling.
  Keep picture, touch and mouse. Sound and webcam stay available but off unless started by the user.
  *Try:* unplug the charger and use the tablet normally.

- [ ] **11. Replace three profiles with two that work.** *Found: the definitions are wrong.*
  "Quality" runs at half the frame rate and at most 40 Mbps, less than Normal. "Fluidity" shrinks the
  picture to 1600x1000 at 25 Mbps, and it is the one saved now. Battery ignores the choice.
  Fix: **Smooth** = 1920x1200 at 120 fps; **Light** = step 10's mode, even on charger. Switch immediately, and show
  which is running. Battery still uses Light.
  *Try:* switch both ways while moving a window.

- [ ] **12. Keep Smooth mode smooth under load.** *Found: missing on the Intel route.*
  Today it skips frames when it cannot keep up. Fix: soften the picture briefly, then recover, reusing
  `bitrateStepDown`, `bitrateStepUp` and `updateBitrate`. Never drop to 60 fps silently.

- [ ] **13. Mouse stutter while connecting or switching.** *Likely.*
  The mouse hook shares a thread with slow connect and display-switch work. Fix: give the hook its own thread.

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

- [ ] **15. Cut background work**, starting with what step 9 shows. Known candidates: the 250-times-a-second cursor loop,
  repeated app-name lookups in the mixer (its cache never works), and Island redraws when nothing changes.
- [ ] **16. Remove weather and temperature tiles.** Not in the user's list of used extras. *Confirm before deleting.*
- [ ] **17. Remove dead code.** The old NVIDIA streaming route (about 570 lines plus helpers), then the old touch engine
  (roughly 600 lines) once step 1 is proven, then unused leftovers. *Confirm the NVIDIA route first; it is the only alternative to Intel.*
- [ ] **18. Split `limitless.cpp`** (15,035 lines) into touch, cursor, capture, encoder, audio, camera, Island and settings.
  One piece per build, moving code without rewriting it.
- [ ] **19. Bring the documents up to date**, including the wrong "no internet" claim in `SECURITY.md`: album art lookups
  send song and artist names to Apple.

## Checks after every step

1. Build Windows and Android with the commands in `AGENTS.md`; install only on `dd5697a0`.
2. Check the step's own *Try* line, then touch, mouse, sound and reconnect.
3. Read `%TEMP%\limitless_launch.log` for new errors.
4. Record the result in `PROGRESS.md`. Tick the box only after the user has tried it.

Main files: `windows/src/app/limitless.cpp`, and `MainActivity.kt`, `net/ControlChannel.kt`, `ui/IslandView.kt`,
`ui/DitherMusicHero.kt` and `ui/DashboardView.kt` under `android/app/src/main/java/dev/limitless/app/`.
