# MilkDrop Visualizer follows the music's structure: design

## Intent
Today the MilkDrop Visualizer changes presets on a clock: a change is due every 16 s plus a random 0-10 s, the
first loud beat after that triggers it, and every automatic change is the same 5 s blend. Changes land mid-phrase,
drops get nothing special, and the screen never builds tension.

This change makes it behave more like a VJ at a psytrance night: changes follow the track's phrases and drops, the
kind of transition fits the moment (hard cut on a drop, blends in long stretches, calm intro and outro), and each
track keeps one visual family. It is the first step of a planned auto-VJ, which will later also mix Shadertoy
scenes and video loops; the VJ logic is therefore built as its own part, not woven into the MilkDrop view.

The user listens mostly to dark psy, psycore, hi-tech and tekno (160-215 BPM) with the visualizer on. They cannot
yet tell how the rules will feel, so tuning by ear after the first build is expected and must be cheap.

## Goals
- Preset changes follow the track's structure: drops, phrase boundaries, texture changes, intro and outro.
- Transition style depends on the moment (rule table below).
- One visual family per track; a new track starts a new family.
- Every threshold lives in one header of named constants; retuning is an edit and a rebuild.
- A debug overlay shows what the analysis detected and why each change happened, so the user can tune by ear.
- Pure analysis and decision logic, unit-tested per `docs/testable-core-pattern.md`.

## Non-goals
- Shadertoy scenes, video loops, layering or mixing sources (later auto-VJ work).
- An LLM or any network service choosing presets.
- Live-only analysis for internet radio (radio keeps today's timer behaviour).
- Pre-analysing the next track in the playlist before it starts.
- Saving analysis results to disk.
- DJ mixes and live sets (files over 20 minutes): they keep the timer behaviour (user's decision).
- Preparing presets off the main thread (a libprojectM patch).
- Exposing the individual thresholds in Preferences.

## Anti-goals
- Changes firing every few seconds on tekno's "7 bars on, 1 off" patterns (a 1-bar pause is not a drop).
- Hard cuts that land visibly late after the drop.
- A visible jolt when the analysis arrives mid-track or after a seek.
- More than one flash per track, or a flash when macOS's dim-flashing-lights setting is on.
- Any extra stutter or frame drop during normal playback from the background analysis.

## Findings that set the numbers
A throwaway analysis of 42 of the user's tracks (14 Psy/Core, 8 HiTech, 10 SoundCloud psy, 10 Tek; no DJ sets),
medians:

| | Core | HiTech | SoundCloud | Tek |
|---|---|---|---|---|
| Tempo | 174 BPM | 190 | 191 | 162 |
| One bar | 1.38 s | 1.26 s | 1.26 s | 1.48 s |
| Bars with kick | 85% | 73% | 85% | 73% |
| Intro before first kick | 20 bars | 12 | 10 | 32 |
| Kick pauses of 2+ bars per track | 4 | 4 | 5 | 3 |
| Longest unbroken kick stretch | 3.5 min | 1.6 min | 2.4 min | 1.5 min |
| Time between detected section changes | 85 s | 64 s | 43 s | 127 s |

- Pauses are mostly 2-4 bars; the kick returning after one is the "drop" of this music. Long quiet breakdowns are rare.
- Most change happens above the kick (leads, acid lines, hat density) during 1-3 minute kick stretches.
- One tek track repeated "7 bars kick, 1 bar silent" for minutes; most tek tracks had no 1-bar pauses.
- Tempo from a single global estimate matched the BPM in 8 of 8 file names to 1-2%, failed on 1 of 42 (reported 92).
  A 1% error over a 9-minute track drifts a fixed bar grid by about 4 bars, so the beat tracker must follow the actual
  beats, not a fixed tempo. Drops shared the same 8-bar phrase position 46% of the time (chance 12.5%): phrases are
  real even though the fixed grid drifted.
- The prototype (Python, numpy) took 1-3 s per track including decoding; native code should be well under that.

## Approaches
1. **Read the track ahead (chosen, user's decision).** When a track starts, decode the file a second time on a
   background thread and build a map of the whole track. Changes land exactly on phrase boundaries, the next preset
   can be prepared before a drop, drops can be ranked (needed for "flash on the biggest drop"), the beat tracker sees
   the whole track, and seeking is free. Costs about a second of background work per track and cannot read endless
   streams (they fall back to the timer).
2. Live only, from the audio as it plays. Simpler and works for radio, but texture changes are recognised several
   bars late and off the phrase, the phrase grid is guessed for the first minutes, and drops cannot be ranked. Most
   of the rule set depends on knowing the structure, so this gives a weaker version.
3. A mix of both. Adds little: the timer fallback already covers what approach 1 cannot read.

## Design

### Parts
- **`TrackAnalysisCore` (pure, `src/Core/`)**: mono float samples plus sample rate in, a `TrackMap` out. No SDK.
  Takes an abort predicate so a track change stops it.
- **`VJDirectorCore` (pure, `src/Core/`)**: given the `TrackMap`, the playback position, the time since the last
  change and the settings, decides what happens now and next: nothing, a blended change, a hard cut, dimming, a
  flash, a new family. Owns all rule constants (`VJRules.h` or a constants block at its top).
- **`MVTrackAnalyzer` (integration)**: on a new track with a known length, opens it for decoding through
  foobar2000's input API on a background queue, downmixes to mono, feeds `TrackAnalysisCore`, and delivers the map
  to the main thread. Cancels the previous job on track change. Keeps maps in memory for the session, keyed by path
  and subsong (about 50 tracks, least recently used dropped).
- **The visualizer view** asks the director each frame (or each audio tick) and executes the decision with the
  existing preset loading, blending and the existing preset family logic.

### TrackMap
- Beat times from a tracker that follows local tempo (tempo range 130-230 BPM), bars of 4 beats, and the phrase
  phase: the 8- and 16-bar offset that best lines up the drops and texture changes.
- Per bar: kick or bass present, and low, mid and high band energy.
- Pauses (start bar, length), drops, each drop's strength (the full-band loudness jump, 2 bars after vs 2 before),
  and which drop is the biggest (the strongest; near-ties go to the longer pause before).
- A drop is the bar where the kick returns after a pause of 2+ bars and then keeps going for at least 4 bars; the
  first kick after the intro is exempt from the 4-bar rule. Drops are at least 16 bars apart: a later drop within 16
  bars of the last kept one is dropped unless it is 3+ dB stronger, when it takes that slot; the intro-end drop is
  never replaced (user's decision, after a listening check).
- Texture changes: bars where the low, mid and high energy balance shifts, found with a novelty curve over bars.
- Intro end (first steady kick) and outro start (last steady kick).
- A steady-kick flag: false when the kick is present in under half the bars or the tempo is unreliable. Such tracks
  (jazz, ambient) use the timer behaviour.

### Rules (all numbers are named constants)
| Moment | What happens |
|---|---|
| Track change | A blended change (long blend) into a new preset family at the start of the track, once the map is in. Within a track, changes stay in the family. |
| Intro and outro | Calm: changes only on 32-bar boundaries, long blends (the existing blend length, upper end). |
| First kick after the intro | Counts as a drop: hard cut (it may also be the biggest drop). |
| Long kick stretch | Change on a 16-bar boundary when a texture change falls in that phrase; otherwise change at the cap (32 bars); never sooner than 8 bars after the last change. Blended. |
| Pause of 1 bar | No change. Optional small accent only. |
| Pause of 2-3 bars | No dim (user's decision, after a listening check). |
| Pause of 4+ bars | Dim gradually during the pause. |
| Drop (kick returns after 2+ bars and stays 4+ bars) | Hard cut to a new preset, exactly on the drop. Resets the 8/32-bar counters. |
| Biggest drop of the track | The hard cut plus one short brightness flash (about 200 ms decay), when the flash setting is on and macOS's dim-flashing-lights setting is off. At most once per track; no flash when the lock blocked the cut. |

Pace setting: calmer (cap 64 bars), default (cap 32), busier (cap 16). Minimum gap stays 8 bars.

### Preset families
- A family is a top-level category of the preset folder (in Cream of the Crop: Fractal, Hypnotic, Geometric and
  so on, about 12). Single folders are too small: about half of the user's ~190 folders hold under 20 presets and
  many hold 1-5, while a track gets 10-15 changes.
- While following a track, the visualizer picks presets itself, whatever the Shuffle, "Keep to similar presets" and
  "Similar by" settings say (user's decision, after a listening check; this replaces the first plan of using the
  "Keep to similar presets" order inside the category):
  - at the track start, and on the drop that starts the family when the start blend was skipped, a different
    top-level category;
  - every other change, a random preset of the current category, preferring another subfolder than the current
    preset's, then the same subfolder; never the current, failed or excluded presets, and unshown ones first. When
    the whole category has been shown, a new run starts for that category alone.
- Shuffle, "Keep to similar presets" and "Similar by" apply only to the timer and the manual keys. On the Preferences
  page they sit with auto-advance, random extra and "Change preset on the beat" under the note "When the structure
  can't be followed:" (user's decision).

### Timing a hard cut on the drop
Presets load on the main thread inside `projectm_load_preset_file`, which can take long enough to see. The director
knows the drop time ahead, so the view starts the load early by the hard-cut lead: the moving average of the last 5
measured load times, capped at 0.25 s so one slow shader compile does not pull later cuts visibly early, so the new
preset's first frame lands close to the drop.

The load (parsing, shader translation and GPU compile, all on the main thread with the GL context) freezes the
outgoing preset for its duration, just before the drop. Every preset change already freezes like this today, so
version 1 accepts it (my call) and shows the last load time in the debug overlay. If the user finds it noticeable,
preparing presets off the main thread needs a libprojectM patch: a separate later step, not in this design.

### Playback position
Taken from the same clock the audio feed uses (the visualisation stream's time, which follows what is heard), mapped
to the track's time. A seek simply looks up the new position: a gap of more than 0.5 s between frames, or any
backward jump, also counts as a seek, so nothing fires for what was jumped over. Playback pause freezes the
director's counters.

### Fallback and switch-over
The timer behaviour (today's auto-advance, random extra, beat changes) runs for endless streams (unknown length),
files longer than 20 minutes (DJ mixes and live sets, user's decision), when analysis fails or is cancelled, and for
tracks without a steady kick. While a map is expected (the first seconds of a track), the timer is held off for up to
5 s so it does not fire a change at a random moment just before the track-start blend. When a map
arrives mid-track, the current preset stays; the next change follows the director. No change is forced at the
moment of arrival.

### Streams
Anything foobar2000 knows the length of is read ahead through foobar2000's own file layer. Bandcamp songs from the
Bandcamp component go through its 128 MB block cache, so the read-ahead downloads a song once and playback reuses it.
Other single tracks from a web address may download twice; acceptable, to be confirmed while building.

### Settings (Preferences, MilkDrop Visualizer page)
- "Follow the music's structure": on by default. Off gives today's behaviour unchanged.
- Pace: calmer, default, busier.
- "Flash on the biggest drop": on by default.
While following the structure, the auto-advance, random extra, beat-change, shuffle and similar-preset settings
apply only to the fallback and the keys (user's decision for the last two).

### Keys
- Arrow keys and R still change presets by hand; a manual change resets the director's counters.
- L (lock) still blocks every automatic change, including drop cuts.
- A new key toggles the debug overlay (my call: D). It shows the bar and its position in the 16-bar phrase, kick on or
  off, the next detected drop and its distance, the reason for the last change (drop, texture, cap, intro, fallback
  and why), and the pace.

### Tests
- `TrackAnalysisCore` on synthetic signals: a click-track kick at 150-210 BPM with known pauses, tempo drift and a
  1-bar-gap pattern, checking beats, drops, pause lengths and that 1-bar gaps are not drops.
- `VJDirectorCore` on hand-built `TrackMap`s: the rule table row by row, the 8-bar minimum, the cap per pace, the
  single flash, reset on manual change and on drop, fallback cases.
- My call: a small developer tool (not shipped, not in the release) that runs `TrackAnalysisCore` on a decoded file
  and prints the bar-by-bar line used during the investigation, for tuning against the user's library. User audio
  never goes into the repo.

## Constraints
- Apple Silicon only, foobar2000 v2 for Mac, libprojectM 4.1.8 with the repo's patches.
- Build and test only through `components/foo_vis_milkdrop/Scripts/` (CLAUDE.md).
- Analysis runs on a background queue at utility priority and must not cause frame drops.
- No network access of its own; streams are read only through foobar2000's file layer.
- No new disk writes.
- Release: bump `MILKDROP_VISUALIZER_VERSION`, add component and root changelog entries, update the component
  README's Transitions section, and write `docs/` notes for any SDK or projectM finding (CLAUDE.md).

## Left to the builder
- The beat-tracking and novelty algorithms and their internal parameters, within the findings above.
- How the dim and flash are drawn (an overlay pass after projectM renders is the expected route).
- The exact MediaAccessibility call for the dim-flashing-lights setting.
- How the director plugs into `PresetCycleCore`'s family logic to force a new family at a track change.
- Whether decoding at the file's own sample rate or a fixed lower rate is better for speed.
