# Playback, audio and subtitle features: design

Date: 2026-12-27. Target release: 1.4.0 (minor: new features), together with the unreleased
fullscreen-exit fix already on `main`.

## Intent

Kvikplay is a minimal, speed-first player. These six additions close the most common gaps users
hit in everyday watching (out-of-sync audio, end-of-video behaviour, unreadable subtitles, quiet
files, late-night listening, discoverability of keys, waiting between episodes) without adding a
settings window or visual clutter. Every feature exists on macOS and Windows alike; none needs an
OS API, so nothing goes through `PlatformIntegration`.

## Goals

1. **Audio delay**: shift audio earlier/later in 100 ms steps, the same way subtitle delay works.
2. **When a video ends**: a setting, **Play Next** (default, today's behaviour) or **Stop**; plus
   `L` to loop the current video.
3. **Subtitle look**: size, vertical position and a background box, all remembered.
4. **Volume up to 150 %** and a **night mode** that tames loud peaks.
5. **`?`** opens the existing Help & Shortcuts dialog.
6. **Instant next file**: the next file in the folder is read ahead so the switch is quick.

## Non-goals

- Skip intro/credits (dropped).
- A "Repeat" choice in the end-of-video setting (only Stop or Next were wanted; `L` covers looping).
- A settings window; everything stays in the right-click menu.
- Subtitle fonts, colours or outline settings beyond the background box.
- Restyling ASS/SSA subtitles that carry their own styles (see subtitle section).
- mpv playlist-based preloading or gapless audio.

## Anti-goals (a failure even if it works)

- Anything that blocks the GUI thread (disk reads, synchronous mpv calls in hot paths).
- Toggling night mode silently turning dialogue boost off, or the other way round.
- A setting that behaves differently on macOS and Windows.
- More menu clutter than needed: each feature adds at most one submenu or a few items.

## Constraints (from the repo)

- All mpv writes async (`mpv_set_property_async`, `mpv_command_async`).
- Settings live in `SettingsManager` (JSON); new keys get defaults that reproduce today's
  behaviour.
- Untrusted names (file names in OSD) stay `Qt::PlainText`.
- Tests use `CHECK()`; pure logic goes in small units that can be tested without a window.
- Every new key and menu item is listed in `HelpDialog` and the README (every setting with its
  default).

## Approaches considered

**Audio filters.** Today `MpvController::setDialogueBoost` writes the whole `af` property, so a
second filter would overwrite it.
- **One builder (chosen):** the controller keeps the on/off state of each filter and rebuilds the
  full `af` string from it on every change, in a fixed order. Deterministic, testable as a pure
  function.
- Labelled `af add`/`af remove` per feature: less code, but async commands can land out of order
  and filter order isn't fixed. Rejected.

**Instant next.** Local SSD opens are already fast; the delay users feel is on network drives,
HDDs, USB sticks, or a black flash between files.
- **Read-ahead (chosen):** shortly before the end, a background thread reads the start of the next
  file so the OS has it cached. Small, no change to how files load.
- mpv playlist with prefetch: mpv prepares the next entry itself, but it rewires end-of-file
  handling, resume positions and the new Stop setting for little gain on local files. Rejected.
- **Measure later:** timing "end of video → first frame of next" needs the running app, which
  isn't started in this session; the read-ahead goes in now and a black flash, if seen by hand, is
  a follow-up.

## Design

### 1. Audio delay
- `MpvController::setAudioDelay(double s)` / `adjustAudioDelay(double)` via `audio-delay`, observed
  like `sub-delay`; `MediaPlayer` passes through.
- Keys: **Shift+Z** (audio earlier, −0.1 s) and **Shift+X** (later, +0.1 s), next to Z/X for
  subtitles. OSD: `Audio Delay: %1 ms`.
- Menu: an **Audio** group in the audio-track submenu or next to Dialogue Boost, mirroring the
  subtitle items: "Audio Earlier", "Audio Later", "Reset Audio Timing (now N ms)" (reset hidden or
  disabled at 0).
- Lifetime: like subtitle delay, it lasts for the session (not reset per file, not saved).

### 2. When a video ends
- Setting `endOfFileAction`: `next` (default) | `stop`. Menu: Settings → **When a Video Ends** →
  Play Next / Stop (radio items).
- `MainWindow::onMediaEnded()`: always clears the resume position as now; calls
  `playNextInFolder()` only for `next`. With `stop`, playback stays paused on the last frame
  (`keep-open=yes` already). Pressing Space on the ended video plays it from the start.
- **`L`**: toggles looping of the current video (`loop-file=inf` / `no`). OSD `Loop: On` / `Loop:
  Off`. Not saved; switched off when another file opens. While looping, the end action never fires.
  Also a checkable "Loop This Video" menu item.

### 3. Subtitle look
- Settings: `subtitleScale` (default 1.0, range 0.5–2.0, step 0.1), `subtitlePosition` (default:
  today's placement, i.e. `sub-pos` 100 with `sub-margin-y` 70; Up/Down move it in steps of 5,
  range 50–100), `subtitleBackground` (default off).
- mpv: `sub-scale`, `sub-pos`, and for the box the mpv option that draws an opaque background
  behind text (check the bundled mpv version's docs: `sub-border-style=background-box` or the
  older `sub-back-color` + opaque border style).
- Menu, in the Subtitles submenu: "Larger", "Smaller", "Move Up", "Move Down", "Background Box"
  (checkable), "Reset Look". OSD shows the new value (`Subtitle Size: 120 %`, `Subtitle Position:
  90`).
- ASS/SSA subtitles with their own styles: size applies (`sub-ass-override` only as far as needed
  for scale), positioning and box are left to the file. Plain-text subs (SRT, VTT, embedded text)
  get all three.
- Applied once at startup and on change; no keys (keeps the key map small).

### 4. Volume to 150 % and night mode
- mpv `volume-max=150`; `MpvController::setVolume` clamps to 0–150; saved volume accepts up to 150.
- `VolumeControl` slider range 0–150; the part above 100 % is drawn in a warning colour, and the
  percent label shows the real value. Scroll/arrow steps unchanged.
- **Night mode**: setting `nightMode` (default off), menu item next to Dialogue Boost. A
  compressor/limiter that lowers loud peaks (e.g. `acompressor`, tuned by ear by the builder).
- **Filter builder**: a pure function `buildAudioFilterChain(bool dialogueBoost, bool nightMode)`
  returns the `af` string in a fixed order (night mode compressor first, then dialogue
  normaliser), empty when both are off. Both setters update state and write `af` once.

### 5. `?` shows shortcuts
- `?` (and Shift+/ on layouts where that is what arrives) calls `showHelpDialog()`. Add `?`, `L`,
  Shift+Z/X to the dialog's list.

### 6. Instant next file
- When end action is `next`, not looping, and remaining time drops below 30 s (or the file is
  shorter than 30 s, right after load), find `m_folderIndex.next(current)` and start a read-ahead
  on a worker thread (`QThreadPool`/`QtConcurrent`): open the file, read the first 16 MB in chunks,
  close. One read-ahead per file; cancelled (flag checked between chunks) when a different file
  opens. Errors are ignored silently (it is only a hint).
- No change to `openFile` or mpv loading.

## Left to the builder

- Exact night-mode filter parameters and the warning colour (match the existing palette).
- Menu placement details within the stated submenus, and exact wording (run through ux-copy).
- How to structure the read-ahead worker and its test (a test that read-ahead starts at the
  threshold and is cancelled on file change is expected; the disk effect itself isn't tested).

## Done when

- All six features work on macOS and in the Windows CI build; tests cover the filter builder,
  volume clamp, end-of-file decision, settings defaults/persistence and read-ahead triggering.
- README (settings with defaults, keys, What's new), CHANGELOG Unreleased and HelpDialog updated.
- `/code-review high` passes, plus the accessibility review for the new menu items and slider.
