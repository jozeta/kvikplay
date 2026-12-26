# Playback, Audio and Subtitle Features Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Audio delay, end-of-video setting + loop, subtitle look, volume to 150 % + night mode, `?` for shortcuts, and read-ahead of the next file.

**Architecture:** Pure decisions (filter chain, end-of-file, read-ahead trigger) go in a new
`src/player/PlaybackLogic.*` unit tested without mpv. `MpvController` gets async setters for the
new mpv properties. A small `ReadAhead` worker warms the OS cache on a thread pool. `ContextMenu`
gains items driven by `MenuState`; `MainWindow` wires keys, menu signals and settings.

**Tech Stack:** C++20, Qt 6 Widgets/Concurrent, libmpv.

**Spec:** `docs/superpowers/specs/2026-12-27-playback-and-audio-features-design.md`

## Global Constraints

- No blocking mpv or disk calls on the GUI thread (`mpv_set_property_async`, `mpv_command_async`; disk reads on a worker).
- Same behaviour on macOS and Windows; no `PlatformIntegration` changes.
- New settings default to today's behaviour: `endOfFileAction` = `next`, `subtitleScale` = 1.0, `subtitlePosition` = 100, `subtitleBackground` = false, `nightMode` = false.
- Volume range 0–150 everywhere (mpv `volume-max=150`, controller, settings, slider).
- Steps: audio delay ±0.1 s; subtitle scale ±0.1 in 0.5–2.0; subtitle position ±5 in 50–100.
- Read-ahead: start when < 30 s remain, read at most 16 MB in chunks, cancellable between chunks, errors ignored.
- OSD/menu text plain; file names `Qt::PlainText`. Tests use `CHECK()`.

## Review Focus

1. Corrupt or out-of-range values in config.json (scale 9, position -3, volume 400, unknown end action) → clamped/ignored, defaults kept. Test in Task 1.
2. Toggling dialogue boost while night mode is on (and back) → both filters survive. Test in Task 2.
3. Looping on + end action Next → the video loops, never advances. Test in Task 2.
4. Read-ahead on a file that can't be opened or a file shorter than 16 MB → no crash, finishes. Test in Task 4.
5. Very short files (< 30 s) → read-ahead starts once, right away; not again on every position tick. Test in Task 2.

---

### Task 1: Settings

**Files:** Modify `src/config/SettingsManager.h/.cpp`; Test `tests/TestSettings.cpp`

**Interfaces — Produces:**
- `enum class EndOfFileAction { Next, Stop };` (in `SettingsManager.h`)
- `EndOfFileAction endOfFileAction() const; void setEndOfFileAction(EndOfFileAction);` JSON `"endOfFileAction": "next"|"stop"`
- `double subtitleScale() const; void setSubtitleScale(double);` clamp 0.5–2.0, JSON `subtitleScale`
- `int subtitlePosition() const; void setSubtitlePosition(int);` clamp 50–100, JSON `subtitlePosition`
- `bool subtitleBackground() const; void setSubtitleBackground(bool);`
- `bool nightMode() const; void setNightMode(bool);` + `signal nightModeChanged(bool)`
- `setVolume` and load clamp to 0–150.

- [ ] Test: defaults as in Global Constraints; each round-trips through `save()`/`load()`; `setSubtitleScale(9)` → 2.0, `setSubtitlePosition(-3)` → 50, `setVolume(140)` → 140, `setVolume(400)` → 150; a config.json with `"endOfFileAction":"bogus"` loads as `Next`.
- [ ] Run `ctest --test-dir build-debug -R test_settings` → FAIL (no such members).
- [ ] Implement.
- [ ] Run → PASS. Commit `feat(settings): end-of-video action, subtitle look, night mode, volume to 150`.

### Task 2: Playback logic (pure)

**Files:** Create `src/player/PlaybackLogic.h/.cpp`, `tests/TestPlaybackLogic.cpp`; Modify `CMakeLists.txt` (add to app sources and a `test_playback_logic` target linking Qt6::Core with SettingsManager.h for the enum).

**Interfaces — Produces:**
- `QByteArray buildAudioFilterChain(bool dialogueBoost, bool nightMode);` night mode first, then `dynaudnorm=f=75:g=25:p=0.55`, joined by `,`; empty when both off. Night mode filter: `acompressor=threshold=-24dB:ratio=4:attack=5:release=250:makeup=2` (constant `kNightModeFilter`).
- `bool shouldAdvanceAtEnd(EndOfFileAction action, bool looping);` true only for `Next` and not looping.
- `bool shouldStartReadAhead(double position, double duration, bool alreadyStarted, EndOfFileAction action, bool looping);` true when not started, action Next, not looping, duration > 0, and `duration - position < 30.0`.

- [ ] Tests: chain for (F,F) == "", (T,F) == dynaudnorm, (F,T) == compressor, (T,T) == compressor+","+dynaudnorm; `shouldAdvanceAtEnd(Next,false)` true, `(Next,true)` false, `(Stop,false)` false; read-ahead: (100,130,false,Next,false) true, (90,130,…) false, already-started false, Stop false, looping false, duration 0 false, short file (0,20,false,Next,false) true.
- [ ] Run → FAIL (missing target). Implement. Run → PASS. Commit `feat(player): pure decisions for filters, end of file and read-ahead`.

### Task 3: MpvController additions

**Files:** Modify `src/player/MpvController.h/.cpp`, `src/player/MediaPlayer.h/.cpp`; Test `tests/TestPlayback.cpp`

**Interfaces — Consumes:** `buildAudioFilterChain`. **Produces** (on both controller and `MediaPlayer` facade):
- `double audioDelay() const; void setAudioDelay(double); void adjustAudioDelay(double);` signal `audioDelayChanged(double)`; observed property `audio-delay`.
- `void setNightMode(bool);` `setDialogueBoost` now also goes through the chain (`m_dialogueBoost`, `m_nightMode`).
- `void setLoopFile(bool); bool isLoopingFile() const;` (`loop-file` `inf`/`no`).
- `void setSubtitleScale(double); void setSubtitlePosition(int); void setSubtitleBackground(bool);` (`sub-scale`, `sub-pos`, background via `sub-border-style` = `background-box` / `outline-and-shadow`; check the bundled mpv's option name with `mpv --list-options` and fall back to `sub-back-color` + `opaque-box` if older).
- Option `volume-max=150` at init; `setVolume` clamps 0–150.
- `MediaPlayer::initialize` applies night mode and subtitle look from settings.

- [ ] Tests (real mpv, read back with `mpv_get_property_string`): after `setAudioDelay(0.3)` → `audio-delay` 0.300000; `setDialogueBoost(true); setNightMode(true)` → `af` contains both labels' filter names; `setDialogueBoost(false)` → `af` contains only `acompressor`; `setVolume(140)` → `volume()` 140; `setLoopFile(true)` → `loop-file` "inf"; `setSubtitleScale(1.2)` → `sub-scale` 1.200000.
- [ ] Run → FAIL. Implement. Run → PASS. Commit `feat(player): audio delay, night mode chain, loop, subtitle look, volume to 150`.

### Task 4: ReadAhead worker

**Files:** Create `src/player/ReadAhead.h/.cpp`, `tests/TestReadAhead.cpp`; Modify `CMakeLists.txt` (Qt6::Concurrent if needed; QThreadPool is enough).

**Interfaces — Produces:** `class ReadAhead` with `void start(const QString& path); void cancel(); bool isRunning() const; qint64 lastBytesRead() const;` (`static constexpr qint64 kMaxBytes = 16 * 1024 * 1024`, 1 MB chunks, shared atomic cancel flag; a new `start` cancels the previous one). Destructor cancels and waits.

- [ ] Tests: 3 MB temp file → finishes, `lastBytesRead()` == 3 MB; 20 MB file → 16 MB; missing file → finishes with 0; `cancel()` right after `start()` on 20 MB → finishes with < 16 MB or 0 (no hang).
- [ ] Run → FAIL. Implement. Run → PASS. Commit `feat(player): read ahead the next file on a worker thread`.

### Task 5: Menu and volume slider

**Files:** Modify `src/ui/ContextMenu.h/.cpp`, `src/ui/VolumeControl.h/.cpp`; Test `tests/TestContextMenu.cpp`, `tests/TestOverlayBehaviour.cpp`

**Interfaces — Produces:**
- `MenuState` adds `double audioDelay; bool nightMode; bool loopFile; EndOfFileAction endOfFileAction; double subtitleScale; int subtitlePosition; bool subtitleBackground;`
- Signals: `audioDelayAdjusted(double)`, `audioDelayResetTriggered()`, `nightModeToggled(bool)`, `loopFileToggled(bool)`, `endOfFileActionSelected(EndOfFileAction)`, `subtitleScaleAdjusted(double)`, `subtitlePositionAdjusted(int)`, `subtitleBackgroundToggled(bool)`, `subtitleLookResetTriggered()`.
- Audio Timing submenu next to Dialogue Boost: "Audio Earlier" (hint Shift+Z), "Audio Later" (Shift+X), "Reset Audio Timing (now N ms)" (visible when ≠ 0). "Night Mode" checkable beside Dialogue Boost. "Loop This Video" checkable (hint L) in the playing group. Subtitles submenu: "Larger", "Smaller", "Move Up", "Move Down", "Background Box", "Reset Look". Settings → "When a Video Ends" → "Play Next" / "Stop" (exclusive). Help item shows hint `?`.
- `VolumeControl`: range 0–150; above 100 the fill and label turn amber `#ffb340`; `bool isBoosted() const`.

- [ ] Tests: Settings submenu has "When a Video Ends" with "Play Next" checked by default and emits `endOfFileActionSelected(Stop)` when "Stop" is triggered; "Night Mode" and "Loop This Video" exist and are checked from state; Subtitles submenu contains the five look items; audio reset item text "Reset Audio Timing (now 300 ms)" for 0.3. Volume: `setVolume(140)` → slider value 140, `isBoosted()` true; `setVolume(90)` → false.
- [ ] Run → FAIL. Implement. Run → PASS. Commit `feat(ui): menu items for new playback, audio and subtitle settings; volume to 150`.

### Task 6: MainWindow wiring, help and docs

**Files:** Modify `src/window/MainWindow.h/.cpp`, `src/ui/HelpDialog.cpp`, `README.md`, `CHANGELOG.md`

- Keys: Shift+Z/Shift+X audio delay (OSD `Audio Delay: %1 ms`), `L` loop toggle (OSD `Loop: On`/`Loop: Off`), `?` (`Qt::Key_Question`, and Shift+Slash) → `showHelpDialog()`. Existing Z/X keep their no-Shift meaning.
- `onMediaEnded`: clear resume as today; `playNextInFolder()` only if `shouldAdvanceAtEnd(...)`.
- `openFile`: turn loop off; cancel read-ahead; reset `m_readAheadStarted`.
- Position updates: if `shouldStartReadAhead(...)` and `m_folderIndex.next(current)` is non-empty → `m_readAhead.start(next)`, set started.
- Space on an ended video (Stop setting): seek to 0 and play.
- Menu signals → settings + player; OSD for subtitle size (`Subtitle Size: 120 %`) and position.
- HelpDialog lists L, Shift+Z/X, ?. README: settings with defaults, keys, What's new; CHANGELOG Unreleased "Added".
- [ ] Build Debug with no new warnings; full `ctest` passes. Commit `feat: wire audio delay, loop, end-of-video, subtitle look, night mode, read-ahead and ? key`.

### Task 7: Review, release prep

- [ ] `/code-review high` on the branch; fix real findings test-first; full ctest.
- [ ] Merge to main; bump VERSION 1.4.0 (minor: new features) with CHANGELOG/README/Info.plist/.rc; ctest incl. `test_version_consistency`.
- [ ] Push, CI green, signed+notarized Mac zip, Windows CI zip, `gh release create v1.4.0`.
