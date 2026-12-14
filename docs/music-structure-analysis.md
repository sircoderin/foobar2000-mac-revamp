# Music structure analysis (MilkDrop Visualizer)

How the MilkDrop Visualizer reads a track ahead and changes presets on its phrases, drops and texture changes,
what the numbers came from, and how to retune them. Design: `docs/superpowers/specs/2026-12-13-milkdrop-follow-structure-design.md`.

Code, all under `components/foo_vis_milkdrop/src/`:

| Part | File | Role |
|------|------|------|
| Beat tracker | `Core/BeatTrackCore.h` | onset envelope, tempo (130-230 BPM), dynamic-programming beats |
| Track analysis | `Core/TrackAnalysisCore.h` | mono audio in, `TrackMap` out (bars, kick, pauses, drops, texture, intro, outro) |
| Decimator | `Core/MonoDecimatorCore.h` | box-average downsampling to about 22050 Hz while decoding |
| Director | `Core/VJDirectorCore.h` | `TrackMap` + playback position in, a decision per frame out (all rule numbers) |
| Follower helpers | `Core/StructureFollowerCore.h` | which tracks are analysed, why the timer runs, overlay text |
| Integration | `Integration/MVTrackAnalyzer.mm`, `Integration/MVStructureFollower.mm` | background decode through the SDK, map cache, director ownership |

Every threshold is a named `constexpr`: analysis numbers in `TrackAnalysisCore.h`, rule and timing numbers in
`VJDirectorCore.h`. Retuning is an edit and a rebuild.

## What the investigation found

A throwaway Python analysis of 42 tracks (14 Psy/Core, 8 HiTech, 10 SoundCloud psy, 10 Tek; no DJ sets), medians:

| | Core | HiTech | SoundCloud | Tek |
|---|---|---|---|---|
| Tempo | 174 BPM | 190 | 191 | 162 |
| One bar | 1.38 s | 1.26 s | 1.26 s | 1.48 s |
| Bars with kick | 85% | 73% | 85% | 73% |
| Intro before first kick | 20 bars | 12 | 10 | 32 |
| Kick pauses of 2+ bars per track | 4 | 4 | 5 | 3 |
| Longest unbroken kick stretch | 3.5 min | 1.6 min | 2.4 min | 1.5 min |
| Time between detected section changes | 85 s | 64 s | 43 s | 127 s |

- Pauses are mostly 2-4 bars, and the kick returning after one is the "drop" of this music. Long quiet breakdowns
  are rare.
- Most change happens above the kick (leads, acid lines, hat density) during 1-3 minute kick stretches, so texture
  changes, not drops, carry most of a track.
- Tek can repeat "7 bars kick, 1 bar silent" for minutes: a 1-bar pause must never be a drop.
- Drops shared the same 8-bar phrase position 46% of the time (chance 12.5%), so phrases are real.

## Beat tracking: why not a fixed grid

A single global tempo estimate matched the BPM in the file name to 1-2% in 8 of 8 cases, but a 1% error over a
9-minute track moves a fixed bar grid by about 4 bars by the end. The prototype's fixed grid drifted visibly
off the downbeats in long tracks.

So the grid follows the actual beats:

1. **Onset envelope**: the positive log-difference of the kick band (35-110 Hz) plus 0.3 x the normalised full-band
   spectral flux, from 2048-point spectra every 512 samples at 22050 Hz. The log floor sits 30 dB under the loudest
   kick frame so hat leakage in a pause does not read as kicks.
2. **Tempo**: autocorrelation of the smoothed onset over 130-230 BPM, parabolic peak refinement; the normalised peak
   is the confidence.
3. **Beats**: Ellis's dynamic-programming tracker (2007), which lets the period drift locally.
4. **Kick anchors**: only tracked beats that land on a kick (kick-band level near its 90th percentile, and not a pure
   tone) are kept, each moved to the kick onset on a 1.5 ms low-passed envelope. A lone low hit in a breakdown is kept
   only if it lies on the grid of the nearest steady run.
5. **Grid**: anchors kept as they are, gaps between them re-spaced evenly with the locally counted number of beats,
   and the kick-less intro and outro extended along lines fitted to the nearest 64 anchors. The bar phase is the beat
   position where the kick most often returns after a bar or more without it.

The unit test drifts the tempo by 1% over 9 minutes and checks bar starts stay within 40 ms of the true downbeats.

## The structure rules

Per bar (frames whose whole window lies inside the bar, so the next downbeat's kick does not leak in): kick-band,
mid, high and full-band levels. A bar has a kick when its kick-band level is within 6 dB of the track's
90th-percentile bar and no more than 20 dB below the full band.

- **Intro and outro**: the intro ends at the first run of 4+ kick bars; the outro starts after the last such run.
- **Pauses**: runs of no-kick bars between the intro end and the outro start.
- **Kick sections and drops** (the exact rule is the user's decision, after a listening check): a section is a
  maximal stretch of kick bars with no gap longer than 1 bar (`kSectionMaxGapBars`), so Tek's "7 on, 1 off" stays one
  section. A section qualifies at 16+ bars (`kSectionMinBars`), or 8+ when it reaches the outro start or the last bar.
  Its drop is the start of its first run of 4+ kick bars; a section starting before bar 2 has no drop (the track opens
  with the kick). A short kick tease between pauses is no section, so it triggers nothing. The first qualifying
  section's drop is the intro-end drop. Drops are at least 16 bars apart: a later drop within 16 bars of the last kept
  one is discarded, unless it is 3+ dB stronger, when it takes that slot; the intro-end drop is never replaced.
  `pauseBefore` is the gap (no-kick bars) between the previous kick section and this one.
- **Known limits**: Constellar's kick return at 6:05 is still detected as a drop (the section after it is long enough),
  and Signal Being has no drop at 3:00 (cause not yet checked).
- **Drop strength**: full-band dB of the 2 bars after minus the 2 bars before. The "before" level is floored at the
  10th percentile of the non-silent no-kick bars, so a silent intro does not give its drop a jump from the dB floor.
- **Biggest drop**: the strongest; drops within 0.5 dB of it tie, and the longer pause before wins.
- **Texture changes**: peaks of a novelty curve over the band levels and the balance features low minus mid and low
  minus high (so "the mix opens up", mids and highs pulled back under a steady kick, reads as a change; two
  Gaussian-tapered 8-bar windows either side of each bar), on kick bars only, above the 85th percentile of the curve
  over the kick bars only (`kNoveltyPercentile`; pause-straddling bars would inflate it) and an absolute floor of 2 z units, 16+ bars apart, not within 2 bars of a pause edge, the intro
  end or the outro start, and judged at the 8-bar boundary the director snaps it to (`textureSnapBar`, shared with
  the director): a boundary fewer than 8 bars before a drop (rule 5) or fewer than 8 bars after one (the minimum
  spacing after the drop's change) could never fire, so such a candidate is dropped before the 16-bar spacing is
  applied, and no dead bar uses up a slot. The snap depends on the phrase offset, which counts the texture bars, so
  the selection starts from the drops' offset and re-runs until the two agree (at most 4 passes). Only kick bars
  count, both for the z-score (mean and spread over the kick bars) and inside the windows: over all bars, intros and
  breakdowns widen the spread so much that a 3-4 dB shift in the mix (mids pulled back under the kick, "the mix opens
  up") vanished, and pause edges read as changes. Tuning risk: the six features are correlated (a mid shift moves
  mid, full and low-mid), so a single band shift counts about twice; retune the floor with that in mind.
- **Phrase offset**: the bar position mod 8 where the most drops and texture changes land (ties: the lowest).
- **Steady kick**: 32+ bars, tempo confidence 0.1+, an intro end before the outro start, and kick in at least half
  the bars between them. Otherwise the timer runs.

The director (rules in the header comment of `VJDirectorCore.h`) then: a long blend into a new family at the track
start; each drop plays the punch (below); calm 32-bar changes in the intro and outro; in kick stretches a change on an 8-bar
boundary when a texture change snaps to it, otherwise at the pace's cap (64 / 32 / 16 bars) on a 16-bar boundary;
never sooner than 8 bars after the last change or fewer than 8 bars before a drop. Pauses of 4+ bars dim gradually
(user's decision); the biggest drop flashes at most once per track, and never when the lock blocked its cut.

While following, the visualizer picks presets itself (user's decision): a different top-level category at the track
start and on a drop that starts the family, otherwise a different preset of the same category, preferring another
subfolder (`PresetCycle::nextInOtherGroup` / `nextInSameGroup`). Shuffle and the similar-preset settings apply only to
the timer and the keys.

## The preset-load freeze and the punch lead

`projectm_load_preset_file` parses the preset, translates its shaders and compiles them on the main thread with the GL
context held. The outgoing preset freezes for that time, which is the same for every preset change and is accepted
for now; moving preparation off the main thread would need a libprojectM patch.

So the change lands on the kick, the director issues it early by the **punch lead**
(`punchHardCutLead` in `VJDirectorCore.h`): the **load lead** (the moving average of the last 5 measured load times,
`LoadTimeAverage`, 30 ms before the first load is timed, capped at 0.25 s so one slow shader compile does not pull
later drops visibly early) plus `kPunchLeadInSeconds` (0.06 s, the old preset's zoom-out before the switch) plus one
frame (the last measured frame interval, capped at `kMaxFrameLeadSeconds`, 1/30 s, so a stall or pause does not pull
the drop early). The director fires up to one frame late and the switch shows on the first frame after it, so the extra
frame keeps the switch point within one frame before the drop, never after. The debug overlay (D) shows the last load
time.

## The drop punch

A drop does not hard cut. It starts a short transition (`kPunchSeconds`, 0.26 s) with a patched projectM transition
shader (`patches/projectm-4.1.8-soft-transitions.patch`): the old preset zooms out and blurs radially up to the kick,
then the new one starts slightly zoomed in and brighter and settles. The new preset never appears later than the kick.
The view picks it through `projectm_mv_set_next_transition_punch`; when the shader did not compile
(`projectm_mv_has_punch_transition`), drops fall back to the hard cut, and the console says so. Lock (L) still blocks
drops. The numbers (`kPunchZoom`, `kPunchBrightness`, `kPunchBlur`) are in `VJDirectorCore.h`.

Playback position handling: a gap of more than 0.5 s between frames, or any backward jump, counts as a seek, so
nothing fires for what was jumped over and drops already passed do not cut. Backward steps under 50 ms are reporting
jitter and are held at the last position.

## Slow presets

The visualizer draws on the main thread, so a heavy preset (20-30 ms a frame, mostly `BlurTexture::Update` and
`CustomShape::Draw`) stutters the rest of the UI. `SlowPresetCore.h` times `projectm_opengl_render_frame` (CPU wall
time) on steady frames only: Render state, no blend or punch running, no resize, 0.5 s after the load, each frame
capped at 50 ms. When the average stays over 12 ms for 2 s, the preset goes on a stored list (paths relative to the
symlink-resolved preset folder, because the folder scan returns resolved paths) and is excluded alongside presets with
missing textures. If both lists together would exclude every preset, only the missing-texture list is applied.
Sustained outside CPU or GPU load (a build, another heavy app) can push ordinary presets over the budget and mark them
slow; "Forget slow presets (N)" in Preferences clears the list.

While following, a slow preset is not skipped with a blend when the next drop is closer than the blend length plus
the punch lead plus `kSlowSkipDropMarginSeconds` (0.25 s, `shouldDeferSlowSkip`): the drop's cut would force-finish
that blend with a visible jump just before the kick. The preset is still recorded and excluded, and the drop replaces
it.

## Drop marks

While listening, M in the visualizer marks the playback position as a drop. Each press appends a line to
`~/Library/foobar2000-v2/milkdrop-drop-marks.tsv` (file path, subsong, position; native file paths the tool can open)
and the overlay confirms it. Nothing is marked while nothing plays or on a stream, and presses within a second of the
last are ignored. Write failures go to the foobar2000 console (`DropMarksCore.h`, `Integration/MVDropMarks.mm`).

## Tuning with `Tools/track_map.sh`

A developer tool, not in the Xcode project or the release. It decodes each file with ffmpeg to mono 22050 Hz float
(so the analysis runs at decimation factor 1), runs the component's own `analyzeTrack`, and prints the map. It needs
`ffmpeg` and `clang++`; the binary is built on demand into `build/tools/` whenever the tool or a Core header changes.

```bash
cd components/foo_vis_milkdrop
./Tools/track_map.sh ~/Music/some/track.mp3 ~/Music/other/track.flac
```

Output per file (bars 1-based, as in the debug overlay):

```
== track.mp3
   length 6:49, analysed in 1878 ms
   BPM 163.5, 278 bars, phrase offset 1
   steady kick: yes
   intro ends at bar 18 (0:25), outro starts at bar 270 (6:35)
   drops: 18 (0:25, +3.2 dB) 55 (1:19, +4.4 dB) 199 (4:51, +4.3 dB) BIGGEST
   biggest drop: bar 199
   pauses: 53+2 102+1 150+1 196+3 246+1
   texture bars: 58 221
   . no kick, quiet  - no kick  + = # kick with sparse / medium / dense highs
   [ intro end  ] last bar before the outro  D drop  B biggest drop  T texture change
      1 -----------------+=++++==++++==++=+=##=+=#==++=##++=--#=#=++++++
                         D                                    D  T
```

- The bar line is 64 bars per row. `.` and `-` are no-kick bars (quiet: 20 dB under the track's 90th-percentile
  level); `+ = #` are kick bars split into thirds by their 4-11 kHz level. The highs density and quiet marks are
  computed by the tool from the analysis' own band energies; the `TrackMap` only carries kick per bar.
- The marker row under each bar row shows where the director acts. A `D` on the intro end hides its `[`.
- Workflow: run a handful of tracks, play them in foobar2000 with the overlay on (D), and compare where the drops
  and changes land with what you hear. Change a constant, rerun the tool, then `./Scripts/build.sh`.
- `./Tools/track_map.sh --marks [marks-file]` compares the marked drops with the detected ones (default file as
  above): per track the marks, drops, hits (a mark within one bar of a drop), misses and extra drops, then totals. Only
  subsong 0 of each marked track is analysed. Use it to retune the section and novelty constants.
- User audio never goes into the repo.
