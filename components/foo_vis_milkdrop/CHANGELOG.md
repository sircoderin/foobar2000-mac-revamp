# MilkDrop Visualizer Changelog

## [1.2.1] - 2026-12-15

- **Input device**: foobar2000 no longer freezes when the device the visualizer listens to disappears (for example when BlackHole is uninstalled or its driver reloads).

#### Technical
- **Listeners**: Core Audio property listeners run on a private serial queue that only forwards to the main queue; on the main queue, removing the device's IsAlive listener from inside its own delivery deadlocked in `AudioObjectRemovePropertyListenerBlock`.

## [1.2.0] - 2026-12-14

- **Input device**: While foobar2000 is paused or stopped, the visualizer can listen to an input device such as BlackHole 2ch, so Spotify, SoundCloud or any other app drives it, with presets on the timer and beat settings; foobar2000 playback always wins and keeps following the structure.
- **Listen button**: "Listen:" at the bottom right of the visualizer (shown on hover) chooses the device or Nothing; the same choice sits at the top of Preferences.
- **Debug overlay**: D shows "Timer: input device" and the source while the input drives.

#### Technical
- **Capture**: A Core Audio HAL input unit on the chosen device (by its unique ID), opened only once foobar2000 has not been playing for 1 s (so track skips don't open it) and the visualizer is on screen; microphone access is re-checked when foobar2000 becomes active; the I/O callback never allocates or blocks (`try_lock`); a device that dies is reopened once its ID resolves to a live device again (2 s retry).
- **Gate**: `InputSourceCore.h` decides the source, the render state (sound above -60 dBFS, 1 s grace, then the usual settle) and when to open the device.

## [1.1.1] - 2026-12-14

- **Drops**: Land as a short punch (quick zoom, blur and brightness settle) on the kick instead of a hard cut; the old preset is shown right up to the kick.
- **Drop detection**: Drops follow kick sections of 16+ bars, so a short kick tease between pauses no longer triggers one.
- **Texture changes**: Also found when the mix opens up under a steady kick (mids and highs pulled back); a change that would land next to a drop no longer takes the place of one that can play.
- **Slow presets**: Presets that stay too slow to draw are skipped and remembered (just before a drop, the drop replaces them); "Forget slow presets (N)" in Preferences brings them back, and D shows the draw time.
- **M key**: Marks the playing position as a drop, for tuning the detection.

#### Technical
- **Punch**: New transition shader and `projectm_mv_set_next_transition_punch` / `projectm_mv_has_punch_transition` in `projectm-4.1.8-soft-transitions.patch`; the lead is the load lead plus 0.06 s plus one frame; falls back to the hard cut when the shader is missing.
- **Analysis**: Kick sections (gaps of 1 bar allowed), balance features (low minus mid, low minus high) and a kick-bars-only novelty percentile; `pauseBefore` is the gap since the previous kick section; texture bars are checked at the 8-bar boundary the director snaps them to (`textureSnapBar`, shared) against 8 bars before and after each drop.
- **Tools**: `Tools/track_map.sh --marks` compares marks with detected drops.

## [1.1.0] - 2026-12-13

- **Structure**: Preset changes follow each track's phrases, texture changes, intro and outro, read from the whole file in the background ("Follow the music's structure" in Preferences, on by default); a new track starts a new preset category, and changes within a track stay in it.
- **Drops**: A hard cut lands exactly where the kick returns and stays after a pause of 2+ bars; pauses of 4+ bars dim, and "Flash on the biggest drop" adds one short flash per track (off while macOS's "Dim flashing lights" is on).
- **Pace**: Calmer, Default or Busier sets how long a kick stretch can go without a change (64, 32 or 16 bars).
- **Debug overlay**: D shows the bar, phrase, kick, next drop, the reason for the last change and the last preset load time, or why the timer runs.
- **Timer**: Streams, files over 20 minutes and tracks without a steady kick keep the timer; shuffle and the similar-preset settings now apply only to the timer and the keys.

## [1.0.1] - 2026-12-09

- **Starting preset**: Each launch starts with a preset not shown before (random with shuffle on, otherwise the next in order) instead of the one showing when foobar2000 last quit.

## [1.0.0] - 2026-12-09

- **MilkDrop Visualizer**: Renders MilkDrop presets with the bundled libprojectM, driven by the playing music.

## Before the rename (as MilkVanced)

### [0.1.0] - Unreleased

#### Added
- **MilkVanced**: New component; bundles projectM 4.1.8.
- **Panel element**: "MilkVanced" layout element; only the most recently shown panel renders, others offer "Show Here".
- **Preferences**: "MilkVanced" page with preset folder, auto-advance (5-300 s) and shuffle.
- **Visualizer window**: View → "Visualizer Window" or ShellVanced ⇧⌥⌘V opens a standalone, full-screen capable window (Esc leaves full screen, ⌘W closes); panels show "Open in Window" on hover and "Bring Back" while it is open.
- **Beat changes**: Once the auto-advance interval is up, the next strong beat starts the (always blended) change; 5 s later it changes anyway. Toggle in Preferences.
- **Blend length**: Preset blends last 5 s by default, adjustable 1-10 s in Preferences.
- **Similar presets**: Changes stay within the current style folder until all of it has been shown, then a sibling style, then another category; toggle "Keep to similar presets" in Preferences (on by default).
- **Similar by settings (experimental)**: "Similar by: Preset settings" in Preferences picks the next preset among the 5 whose base settings (motion, echo, colour, waves, shapes, shaders) are closest to the current one.
- **Shown presets remembered**: Similar and shuffle changes skip presets already shown in earlier sessions until the whole pack has been seen (kept in milkvanced-shown.bin; starts fresh when the preset folder changes).
- **Missing textures**: Presets whose shaders use image textures that aren't installed are skipped; the console reports how many, and adding the textures brings them back after a restart.
- **MilkDrop timing**: Auto-advance defaults to 16 s plus a random 0-10 s per preset ("Random extra" in Preferences, 0-30 s); → ← R changes blend over 1.7 s.

#### Changed
- **Transitions**: Only soft blend, warp and zoom-blur transitions; the circle, plasma and sweep wipes are gone.

#### Fixed
- **Preset loading crash**: No crash when presets finish loading after start or after a preset-folder change.
- **Display changes**: Moving the visualizer between Retina and non-Retina displays resizes the visuals.
- **ProMotion**: Rendering is capped at 60 frames per second on 120 Hz displays.
- **Hidden views**: Views that are not rendering show black instead of leftover frames when resized.
- **Preset keys**: Arrow/R/L keys only act on the visualizer that is rendering; activating a panel no longer steals keyboard focus, opening the window focuses it.
- **Preset folder**: The folder is no longer re-checked on every preset switch; only the default folder is created automatically.
- **Preset handover**: The page or panel taking over from the window (or another view) continues from the preset that was showing, with the same lock state.
