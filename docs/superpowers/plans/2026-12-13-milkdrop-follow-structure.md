# MilkDrop Visualizer Follows the Music's Structure Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Preset changes in the MilkDrop Visualizer follow each track's phrases, drops, texture changes, intro and outro, using a map of the whole track made ahead of time.

**Architecture:** Three pure C++ modules in `src/Core/` (beat tracking, track analysis to a `TrackMap`, and a director that turns map + playback position into decisions) plus a small LRU map cache. Integration code decodes the playing file on a background queue through the foobar2000 SDK, and a shared follower object owns the current map and director. The visualizer view asks the follower once per frame and executes its decisions with the existing preset loading; a small GL pass draws the dim and flash.

**Tech Stack:** Objective-C++ / AppKit, OpenGL 3.2 core, libprojectM 4.1.8 (patched), foobar2000 SDK 2025-03-07 (`input_helper`, `play_callback_impl_base`, `playback_control`), standalone clang++ test binaries (`Tests/*Tests.cpp`, `Tests/TestHarness.h`).

**Spec:** `docs/superpowers/specs/2026-12-13-milkdrop-follow-structure-design.md`

## Global Constraints

- All paths below are relative to `components/foo_vis_milkdrop/` unless they start with `docs/`, `shared/` or `CHANGELOG.md`.
- Build and test only through `./Scripts/build.sh` and `./Scripts/run_tests.sh`; never call `xcodebuild` directly. After adding files, `./Scripts/build.sh --regenerate`. A build counts only when it prints `BUILD SUCCEEDED`.
- Pure modules never include the SDK, AppKit or Foundation, and take time as a parameter (`docs/testable-core-pattern.md`).
- Every rule number lives as a named `constexpr` in `src/Core/VJDirectorCore.h` (analysis numbers in `src/Core/TrackAnalysisCore.h`).
- Apple Silicon only; no network access of the component's own; no new disk writes; analysis at utility QoS.
- Files longer than 20 minutes, endless streams (unknown length) and tracks without a steady kick keep today's timer behaviour.
- Commits: `timeout 10 git commit ...`; on failure or timeout retry with `--no-gpg-sign` and report the unsigned commit. Never push. Never add author names or initials anywhere.
- User-facing text: plain, sentence case, no jargon ("Follow the music's structure", "Pace", "Flash on the biggest drop").

## Review Focus

1. Short or kick-less tracks (a 40 s interlude, an ambient piece, silence) must give `steadyKick == false` without crashing, so the timer runs. Test in Task 3.
2. Seeking past drops and phrase boundaries must not fire a burst of changes or a cut for a drop already passed. Test in Task 4.
3. Skipping tracks quickly while analysis runs must never apply a finished map to a different track. Test in Task 5.
4. Pause, resume, or the same position reported on consecutive frames must not repeat a change. Test in Task 4.
5. Tempo drifting by 1% over a 9-minute track must keep bar starts within 40 ms of the real downbeats to the end. Test in Task 2.

---

### Task 1: Preset families in the preset cycle

**Files:**
- Modify: `src/Core/PresetCycleCore.h`
- Test: `Tests/PresetCycleCoreTests.cpp`

**Interfaces:**
- Produces, on `milk::PresetCycle`:
  - `size_t groupCount() const` — number of top-level groups (the existing `groupOf_` ids: the parent of each preset's folder).
  - `int groupOfPreset(int idx) const` — group id of a preset, `-1` when out of range.
  - `int nextInOtherGroup()` — moves to a usable preset in a different group than the current one and returns its index (same bookkeeping as `pickSimilar`: marks shown, pushes history, sets current). Prefers groups that still have unshown presets; random group when shuffling, otherwise the next group in alphabetical order; within the group, the existing `pickInFolder` rules starting from its first folder with unshown presets. With only one group it behaves like `next()`. Returns `-1` when empty.

- [ ] **Step 1: Write the failing tests** in `Tests/PresetCycleCoreTests.cpp`, building paths like `/p/Fractal/A/1.milk`, `/p/Fractal/B/1.milk`, `/p/Hypnotic/C/1.milk`:
  - `groupCount() == 2` for the Fractal and Hypnotic tree; `groupOfPreset` equal for the two Fractal folders, different for Hypnotic, `-1` for index 99.
  - From a Fractal preset, `nextInOtherGroup()` returns a Hypnotic preset (shuffle on and off).
  - After `nextInOtherGroup()`, `next()` with `setSimilar(true)` stays in Hypnotic until its presets are all shown.
  - A single-group tree: `nextInOtherGroup()` returns the same index `next()` would from an identical cycle.
  - Empty cycle returns `-1`.
- [ ] **Step 2: Run** `./Scripts/run_tests.sh` — expect the new checks to fail to compile (missing members).
- [ ] **Step 3: Implement** the three members in `PresetCycleCore.h` using `groupOf_`, `folders_`, `folderHasUnshown`, `pickInFolder`; reset shown and retry once when no other group has unshown presets (as `pickSimilar` does).
- [ ] **Step 4: Run** `./Scripts/run_tests.sh` — expect all tests to pass.
- [ ] **Step 5: Commit** `feat(foo_vis_milkdrop): preset groups in the preset cycle`.

---

### Task 2: Beat tracking

**Files:**
- Create: `src/Core/BeatTrackCore.h`
- Create: `Tests/SyntheticTrack.h` (test-only signal generator, used by Tasks 2 and 3)
- Test: `Tests/BeatTrackCoreTests.cpp`

**Interfaces:**
- Produces (namespace `vj`):
  - `constexpr double kMinBpm = 130, kMaxBpm = 230;`
  - `struct BeatTrack { double bpm = 0; double confidence = 0; std::vector<double> beats; };` (beat times in seconds, increasing; `confidence` 0-1, the normalised autocorrelation peak).
  - `BeatTrack trackBeats(const std::vector<float> &onset, double framesPerSecond);`
  - `std::vector<float> onsetEnvelope(const std::vector<float> &lowBand, const std::vector<float> &fullFlux);` — per-frame onset strength (positive log-difference of the low band plus 0.3 × normalised full-band flux, as in the investigation script).
- `Tests/SyntheticTrack.h` produces `struct SynthSpec { double sampleRate = 22050; double bpmStart = 175, bpmEnd = 175; int bars = 200; std::vector<std::pair<int,int>> kickOff; /* (startBar, bars) with no kick */ int hatsDenseFromBar = -1; double seconds = 0 /* 0 = from bars */; bool kick = true; uint32_t seed = 1; };` and `std::vector<float> synthesize(const SynthSpec &, std::vector<double> *downbeats);` — kick = 50 Hz sine burst, 90 ms exponential decay, on every beat outside `kickOff`; bass = 80 Hz bursts on the three off-16ths of each beat (rolling psy bass, also muted in `kickOff`); hats = 30 ms white-noise bursts on off-beats, every 16th from `hatsDenseFromBar`; tempo interpolated linearly from `bpmStart` to `bpmEnd`; `downbeats` receives the true bar start times.

- [ ] **Step 1: Write the failing tests** in `Tests/BeatTrackCoreTests.cpp` (compute the onset envelope from the synthetic signal with a small local band-energy helper in the test, hop 512 at 22050 Hz):
  - Steady 150, 175 and 205 BPM: `bpm` within 1% of the truth; every true beat has a tracked beat within 30 ms.
  - Drift 172 → 173.7 BPM (1%) over 400 bars (Review Focus 5): every true beat in the last 16 bars has a tracked beat within 40 ms.
  - Kick pauses of 4 bars every 64 bars: no beat gap larger than 1.5 beat periods (the tracker bridges pauses).
  - Silence: `beats` empty or `confidence < 0.1`; no crash.
- [ ] **Step 2: Run** `./Scripts/run_tests.sh` — expect failure (missing header).
- [ ] **Step 3: Implement** `BeatTrackCore.h`. Tempo: autocorrelation of the onset envelope over lags for 130-230 BPM, parabolic refinement accepted only when the shift is under one lag (the investigation's 92 BPM failure came from an unguarded refinement). Beats: dynamic-programming tracker (Ellis 2007):

```
P = 60 * fps / bpm                       // period in frames
score[t] = onset[t] + max over tau in [round(0.75P), round(1.33P)] of
           score[t - tau] - 100 * (log(tau / P))^2
back[t]  = the argmax tau
start backtrace at the best score within the last P frames; follow back[]
```
- [ ] **Step 4: Run** `./Scripts/run_tests.sh` — expect pass.
- [ ] **Step 5: Commit** `feat(foo_vis_milkdrop): beat tracker for structure analysis`.

---

### Task 3: Track analysis to a TrackMap

**Files:**
- Create: `src/Core/TrackAnalysisCore.h`
- Test: `Tests/TrackAnalysisCoreTests.cpp`

**Interfaces:**
- Consumes: `vj::trackBeats`, `vj::onsetEnvelope` (Task 2); `Tests/SyntheticTrack.h`.
- Produces (namespace `vj`):

```cpp
struct Pause { int startBar; int bars; };
struct Drop { int bar; double strength; };          // strength: full-band dB jump, 2 bars after vs 2 before
struct TrackMap {
    double durationSeconds = 0, bpm = 0;
    std::vector<double> barStarts;                   // seconds, increasing; bar b spans [barStarts[b], barStarts[b+1])
    int phraseOffset = 0;                            // 0..7: phrase boundaries at bars where (b - phraseOffset) % 8 == 0
    std::vector<uint8_t> kick;                       // per bar, 1 = kick/bass present
    std::vector<Pause> pauses;                       // no-kick runs between introEndBar and outroStartBar
    std::vector<Drop> drops;                         // ascending by bar
    int biggestDrop = -1;                            // index into drops
    std::vector<int> textureBars;                    // ascending
    int introEndBar = 0, outroStartBar = 0;
    bool steadyKick = false;
    int barAt(double seconds) const;                 // -1 before the first bar; last bar after the end
    double barStart(int bar) const;                  // extrapolated with the last bar length past the end
};
TrackMap analyzeTrack(const float *mono, size_t frames, double sampleRate, const std::function<bool()> &aborted);
```
- Constants in the header: `kInternalRate = 22050` (input decimated by `max(1, round(sampleRate / 22050))` with a box average), `kFftSize = 2048`, `kHop = 512`, bands kick/bass 35-110 Hz, mid 300-3000 Hz, high 4000-11000 Hz; `kKickThresholdDb = 6` (bar has kick when its low-band level is within 6 dB of the track's 90th percentile); `kSteadyRunBars = 4` (intro ends at the first run of 4+ kick bars, outro starts after the last); `kDropMinPauseBars = 2`; novelty half-width 8 bars over z-scored low/mid/high/full levels, peaks above the 85th percentile, at least 4 bars apart, none within 2 bars of a pause edge or outside `[introEndBar + 2, outroStartBar - 2]`; `kMinBars = 32`; `kMinConfidence = 0.1`.
- Rules: bars are 4 beats; the bar phase (which beat of 4 starts a bar) and `phraseOffset` are the offsets on which the most drop bars and texture bars land (bar phase from beats where the kick returns; ties → 0). Drops = the bar where the kick returns after a pause of 2+ bars, plus `introEndBar` when the intro is 2+ bars. `biggestDrop` = highest strength (ties → longer pause before). `steadyKick` = at least `kMinBars` bars, confidence ≥ `kMinConfidence`, and kick present in at least half the bars between intro end and outro start. When `aborted()` turns true the function returns a default `TrackMap` (`steadyKick == false`). Use a local radix-2 FFT (no frameworks: the test runner compiles plain C++).

- [ ] **Step 1: Write the failing tests** in `Tests/TrackAnalysisCoreTests.cpp`:
  - 175 BPM, 200 bars, kick off at bars 0-15 (intro), 96-99 and 180-199 (outro): `introEndBar == 16`, `outroStartBar == 180`, pauses contain `{96, 4}`, drops == bars `{16, 100}`, `steadyKick`.
  - "7 on, 1 off" for 160 bars (kick off one bar in every 8): `drops` contains only the intro-end drop if any, no drop at the 1-bar gaps; pauses of length 1 are recorded.
  - Hats dense from bar 64 of 160: a texture bar within 2 of 64.
  - Drop strength: in a track with pauses of 2 and 8 bars where the 8-bar one returns 6 dB louder, `biggestDrop` points at that one.
  - `barStarts` within 40 ms of the generator's downbeats (all bars), at 22050 Hz and at 44100 Hz input (decimation path).
  - Review Focus 1: 40 s synthetic at 175 BPM (about 29 bars) → `steadyKick == false`; 60 s of 220 Hz sine with no kick → `steadyKick == false`; 10 s of silence → `steadyKick == false`; none crash.
  - `aborted` returning true from the start → `steadyKick == false` and empty `barStarts`.
  - `barAt`/`barStart`: before the first bar `-1`, inside bar 5 → 5, past the end → last bar; `barStart(barStarts.size() + 2)` extrapolates.
- [ ] **Step 2: Run** `./Scripts/run_tests.sh` — expect failure.
- [ ] **Step 3: Implement** `TrackAnalysisCore.h` to the rules above.
- [ ] **Step 4: Run** `./Scripts/run_tests.sh` — expect pass.
- [ ] **Step 5: Commit** `feat(foo_vis_milkdrop): track structure analysis`.

---

### Task 4: The director

**Files:**
- Create: `src/Core/VJDirectorCore.h`
- Test: `Tests/VJDirectorCoreTests.cpp`

**Interfaces:**
- Consumes: `vj::TrackMap` (Task 3).
- Produces (namespace `vj`):

```cpp
enum class Pace { Calmer, Default, Busier };
struct DirectorSettings { Pace pace = Pace::Default; bool flashBiggestDrop = true; bool flashAllowed = true; };
enum class Action { None, Blend, HardCut };
enum class Reason { None, TrackStart, IntroOutro, Texture, Cap, Drop, BiggestDrop };
struct Decision { Action action = Action::None; Reason reason = Reason::None; bool newFamily = false; bool longBlend = false; int bar = -1; };
struct Visual { float dim = 0; float flash = 0; };   // dim: black overlay alpha; flash: white overlay alpha
struct Status { int bar; int phrasePos; bool kick; double nextDropSeconds; Reason lastReason; Pace pace; };
class Director {
public:
    Director(TrackMap map, DirectorSettings s, bool announceTrackStart, double startPosition);
    Decision update(double position, double hardCutLead);   // at most one decision per call
    Visual visualAt(double position) const;
    void noteManualChange(double position);
    void noteSeek(double position);
    void setSettings(DirectorSettings s);
    Status status(double position) const;
    const TrackMap &map() const;
};
const char *reasonName(Reason r);                        // "track start", "intro/outro", "texture", "cap", "drop", "biggest drop"
```
- Constants: `kMinBarsBetweenChanges = 8`, `kCapBars` = 64 / 32 / 16 for Calmer / Default / Busier, `kTextureSnapBars = 8`, `kTextureWindowBars = 4`, `kCapBoundaryBars = 16`, `kIntroOutroBoundaryBars = 32`, `kDropShadowBars = 4`, `kDimMax = 0.45f`, `kFlashPeak = 0.6f`, `kFlashSeconds = 0.2`.
- Rules (a boundary is the start of a bar `b` crossed since the last call, i.e. `lastPosition < barStart(b) <= position`; only the latest crossed boundary is evaluated):
  1. First `update` with `announceTrackStart`: `Blend`, `TrackStart`, `newFamily = true`, `longBlend = true`.
  2. Hard cut: the first unfired drop with `lastPosition < barStart(drop.bar) <= position + hardCutLead` → `HardCut`, reason `BiggestDrop` for `map.biggestDrop`, else `Drop`. The intro-end drop also sets `newFamily = true` when no TrackStart was announced. Resets the last-change bar to the drop bar.
  3. Boundary in intro (`b < introEndBar`) or outro (`b >= outroStartBar`): fires `Blend`, `IntroOutro`, `longBlend = true` when `(b - phraseOffset) % 32 == 0` and at least 8 bars since the last change.
  4. Boundary in the kick stretch, with `(b - phraseOffset) % 8 == 0` and at least 8 bars since the last change: `Texture` when a texture bar `t` with `|t - b| <= 4` has `b` as its nearest 8-bar boundary (ties → later); otherwise `Cap` when `(b - phraseOffset) % 16 == 0` and bars since the last change ≥ the pace's cap.
  5. Rules 3-4 are skipped when a drop is within the next 4 bars (`kDropShadowBars`).
  6. `visualAt`: inside a pause of 2+ bars, `dim` ramps linearly from 0 at the pause start to `kDimMax` at its end, 0 elsewhere; `flash = kFlashPeak * (1 - dt / kFlashSeconds)` for `0 <= dt < kFlashSeconds` after the biggest drop when `flashBiggestDrop && flashAllowed`, else 0.
  7. `noteSeek(p)`: drops before `p` count as fired, the last position becomes `p`, the last-change bar becomes `barAt(p)`. `noteManualChange(p)`: the last-change bar becomes `barAt(p)`.

- [ ] **Step 1: Write the failing tests** in `Tests/VJDirectorCoreTests.cpp` on hand-built maps (bars exactly 1.4 s, `phraseOffset` 0, intro 0-15, outro from 180, drops at 16 and 100 with 100 biggest, a 4-bar pause 96-99, texture bars 41 and 130), stepping position by 1/60 s:
  - Track start decision first; none when `announceTrackStart` is false.
  - Drop at bar 100 cuts at `barStart(100) - lead` with lead 0.1, reason `BiggestDrop`; bar 16 gives `Drop`.
  - Texture bar 41 fires at bar 40; texture bar 130 fires at bar 128.
  - With no textures, Default fires `Cap` 32 bars after the last change on a 16-bar boundary; Busier after 16; Calmer after 64.
  - Never two changes less than 8 bars apart (sweep the whole track, all paces).
  - No boundary change at bars 96-99 (drop shadow of the bar-100 drop).
  - Intro and outro changes only on 32-bar boundaries with `longBlend`.
  - `visualAt`: dim 0 before bar 96, about `kDimMax / 2` in the middle of the pause, 0 at bar 100; flash 0.6 at the cut time, 0 after 0.2 s, 0 with `flashAllowed = false`.
  - Review Focus 2: `noteSeek` from bar 10 to bar 120 then stepping on → no `HardCut` for bars 16 or 100 and no decision in the first frame after the seek.
  - Review Focus 4: calling `update` twice with the same position returns `None` the second time; positions frozen for 300 frames (pause) give no decisions.
  - `noteManualChange` at bar 50 delays the next `Cap` to bar 82 or later.
- [ ] **Step 2: Run** `./Scripts/run_tests.sh` — expect failure.
- [ ] **Step 3: Implement** `VJDirectorCore.h` to the rules above.
- [ ] **Step 4: Run** `./Scripts/run_tests.sh` — expect pass.
- [ ] **Step 5: Commit** `feat(foo_vis_milkdrop): director for structure-following preset changes`.

---

### Task 5: Background analysis and the map cache

**Files:**
- Create: `src/Core/MapCacheCore.h`
- Create: `src/Integration/MVTrackAnalyzer.h`, `src/Integration/MVTrackAnalyzer.mm`
- Test: `Tests/MapCacheCoreTests.cpp`

**Interfaces:**
- Consumes: `vj::analyzeTrack`, `vj::TrackMap` (Task 3).
- Produces:
  - `vj::MapCache` in `MapCacheCore.h`: `explicit MapCache(size_t capacity = 50)`; `const TrackMap *find(const std::string &key)` (marks recent); `void put(const std::string &key, TrackMap map)`; `uint64_t beginRequest(const std::string &key)` (returns a new generation and makes `key` the wanted track); `bool acceptResult(uint64_t generation, const std::string &key) const` (true only for the latest generation of the wanted key). Key format: `path + "|" + subsong`.
  - `MVTrackAnalyzer` (main-thread API): `+ (instancetype)shared;` `- (void)analyzePath:(NSString *)path subsong:(uint32_t)subsong key:(NSString *)key completion:(void (^)(NSString *key, std::shared_ptr<const vj::TrackMap> map))completion;` (completion on the main thread, map null on failure); `- (void)cancel;` `- (void)shutdown;`. One job at a time on a serial utility-QoS queue; a new request cancels the running one through the abort predicate.
- Decoding: `input_helper::open` for the location with `input_flag_no_seeking | input_flag_no_looping`, `run(chunk, abort)` until done, downmix each chunk to mono float into one buffer, then `vj::analyzeTrack`. An `abort_callback_impl` is aborted by `cancel`, `shutdown` and `g_mvShutDown`. Errors (`exception_aborted`, `std::exception`) give a null map. Console line on success: `[MilkDrop Visualizer] Analysed <file name>: <bpm> BPM, <n> drops, steady kick yes/no (<ms> ms)`.

- [ ] **Step 1: Write the failing tests** in `Tests/MapCacheCoreTests.cpp`:
  - `put` then `find` returns the map; capacity 2 drops the least recently used.
  - Review Focus 3: `g1 = beginRequest("a|0")`, `g2 = beginRequest("b|0")` → `acceptResult(g1, "a|0") == false`, `acceptResult(g2, "b|0") == true`; `beginRequest("a|0")` again → the old `g1` still rejected.
- [ ] **Step 2: Run** `./Scripts/run_tests.sh` — expect failure.
- [ ] **Step 3: Implement** `MapCacheCore.h`, then `MVTrackAnalyzer` (it holds no cache; Task 6 owns it).
- [ ] **Step 4: Run** `./Scripts/build.sh --regenerate` — expect `BUILD SUCCEEDED` (tests run first).
- [ ] **Step 5: Commit** `feat(foo_vis_milkdrop): background track analysis`.

---

### Task 6: Settings and the structure follower

**Files:**
- Modify: `src/Integration/MVConfig.h`, `src/Integration/MVConfig.mm`
- Modify: `src/UI/MVPreferences.mm`
- Create: `src/Integration/MVStructureFollower.h`, `src/Integration/MVStructureFollower.mm`

**Interfaces:**
- Consumes: `vj::Director`, `vj::MapCache`, `MVTrackAnalyzer` (Tasks 4-5).
- Produces:
  - `MVConfig`: `BOOL MVFollowStructure(void)` (default YES) / `MVSetFollowStructure(BOOL)`; `NSInteger MVPace(void)` (0 calmer, 1 default, 2 busier; default 1) / `MVSetPace(NSInteger)`; `BOOL MVFlashBiggestDrop(void)` (default YES) / `MVSetFlashBiggestDrop(BOOL)`. Same storage and change notification as the existing settings.
  - Preferences page: checkbox "Follow the music's structure", popup "Pace" with "Calmer", "Default", "Busier", checkbox "Flash on the biggest drop", placed above "Change preset on the beat"; Pace and Flash disabled while following is off; the existing auto-advance, random extra and beat controls get the note "Used when the structure can't be followed" (one small grey label).
  - `MVStructureFollower` (main thread only):

```objc
@interface MVStructureFollower : NSObject
+ (instancetype)shared;
@property (readonly) BOOL following;        // a director is active for the playing track
@property (readonly) BOOL holdingTimer;     // analysis pending, within 5 s of the track start
- (vj::Decision)updateWithHardCutLead:(double)lead;   // reads playback_control position
- (vj::Visual)visual;
- (void)noteManualChange;
- (NSString *)debugText;                    // multi-line overlay text
- (void)noteLoadMilliseconds:(double)ms;    // the view reports each preset load time
- (void)shutdown;
@end
```
- Position: `playback_control::get()->playback_get_position()` plus `kPositionOffsetSeconds = 0.0` (a named constant in `MVStructureFollower.mm`, tuned in Task 7's manual check if cuts land early or late against the audible kick).
- Behaviour: a `play_callback_impl_base` for new track, seek, stop and pause. On a new track: key from the handle's path and subsong; no analysis when following is off, the length is unknown or ≤ 0, or longer than `kMaxAnalysedSeconds = 1200`. Cache hit → director at once. Otherwise `beginRequest` + `analyzePath`, holding the timer for `kAnalysisHoldoffSeconds = 5`. On completion: `acceptResult` must pass; cache the map; when `steadyKick`, create the director with `announceTrackStart = (position < 10 s)` and `startPosition = position`. Seek → `noteSeek`. Stop → director cleared. Settings notification → `setSettings` (pace, flash; `flashAllowed` from `MADimFlashingLightsEnabled()` when available, MediaAccessibility framework, else YES), following switched off → director cleared. `debugText` lines: `Bar 57 · phrase 9/16 · kick on`, `Next drop in 12.4 s`, `Last change: texture`, `Pace: default`, `Preset load: 38 ms`, or `Timer: analysing…` / `Timer: no steady kick` / `Timer: stream` / `Timer: longer than 20 min` / `Timer: following off`.

- [ ] **Step 1: Add the settings** to `MVConfig` and the Preferences controls.
- [ ] **Step 2: Implement `MVStructureFollower`.**
- [ ] **Step 3: Run** `./Scripts/build.sh --regenerate` — expect `BUILD SUCCEEDED`.
- [ ] **Step 4: Commit** `feat(foo_vis_milkdrop): structure follower and its settings`.

---

### Task 7: The view follows the structure

**Files:**
- Create: `src/UI/MVFadeOverlay.h`, `src/UI/MVFadeOverlay.mm`
- Modify: `src/UI/MVVisualizerView.mm`

**Interfaces:**
- Consumes: `MVStructureFollower` (Task 6), `PresetCycle::nextInOtherGroup` (Task 1).
- Produces: `MVFadeOverlay` — C++ class with `bool create()` (GL 3.2 core program, one full-screen triangle, uniform colour), `void draw(float dim, float flash)` (blend `GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA`: black at `dim`, then white at `flash`; draws nothing when both are 0), `void destroy()`. Created and destroyed with the projectM instance (same context).

- [ ] **Step 1: `MVFadeOverlay`** as above; call `draw` at the end of `mv_drawFrameWithState:` with the follower's `visual`, only for the active renderer.
- [ ] **Step 2: Per-frame decisions.** In the main-thread block posted by `mv_tickFromDisplayLink:`, before `mv_requestLayerDisplay` and only when the view is the active renderer in the Render state, call `mv_followStructure`: ask the follower for a decision with `hardCutLead` = the moving average of the last 5 preset load times (seconds, start 0.03). Execute: `Blend` → `mv_loadIndex:` with `smooth:YES` and a blend of 8 s when `longBlend`, else `MVBlendSeconds()` (add a `_blendOverride` ivar read by `mv_loadPath:smooth:`); `HardCut` → `smooth:NO`; `newFamily` → index from `nextInOtherGroup()` when `MVSimilarPresets()` is on with folder mode, otherwise `next()`. Do nothing (the decision is still consumed) while the preset is locked. Time every `projectm_load_preset_file` call and report it with `noteLoadMilliseconds:`.
- [ ] **Step 3: Timer behaviour only when not following.** `mv_housekeeping` skips auto-advance while `following` or `holdingTimer`; `projectm_set_hard_cut_enabled` is false while following (restored from `MVChangeOnBeat()` when following stops; observe the follower's state change from the same per-frame call).
- [ ] **Step 4: Keys.** Arrow keys and R call `noteManualChange` after loading. D toggles a debug label (bottom left, monospaced 11 pt, white on 50% black, same style family as the existing flash text) refreshed twice a second from `debugText`. L unchanged.
- [ ] **Step 5: Run** `./Scripts/build.sh --regenerate --install` — expect `BUILD SUCCEEDED`; it loads at the next foobar2000 start.
- [ ] **Step 6: Manual check with the user** (restart foobar2000, play a psycore track, press D): the overlay shows bars advancing; the track start blends into another category; the first kick after the intro cuts; a pause dims and the next drop cuts with one flash on the biggest; seeking does not cause a burst; a Bandcamp song gets a map (one download, per the spec); an internet radio stream or a 2-hour set shows a `Timer:` line. If cuts look early or late against the kick, set `kPositionOffsetSeconds` accordingly, rebuild and check again.
- [ ] **Step 7: Commit** `feat(foo_vis_milkdrop): follow the music's structure`.

---

### Task 8: Developer tool, docs and release notes

**Files:**
- Create: `Tools/track_map.cpp`, `Tools/track_map.sh`
- Create: `docs/music-structure-analysis.md` (repo root `docs/`)
- Modify: `README.md`, `CHANGELOG.md` (component), `../../CHANGELOG.md` (root), `../../shared/version.h`

- [ ] **Step 1: Developer tool.** `track_map.sh <file>…` decodes each file with `ffmpeg -ac 1 -ar 22050 -f f32le -` into `track_map` (built on demand with `clang++ -O2 -std=c++17 -I src`), which prints per file: BPM, bars, intro and outro bars, drops with strength, the biggest drop, texture bars, steady kick, and the one-character-per-bar line (`.` no kick quiet, `-` no kick, `+ = #` kick with sparse / medium / dense highs), 64 bars per row with the bar number. Not part of the Xcode project or the release. Run it on two files from `~/Music/Psy/Core` and check the output is believable.
- [ ] **Step 2: Docs.** `docs/music-structure-analysis.md`: the investigation's findings (the spec's table), the beat-tracker choice and why a fixed grid drifted, the drop and texture rules, the preset-load freeze and the hard-cut lead, and how to use `Tools/track_map.sh` for tuning. README "Transitions" section: a "Following the music's structure" subsection (what it does, the three settings, D for the overlay, when the timer is used).
- [ ] **Step 3: Version and changelogs.** `MILKDROP_VISUALIZER_VERSION` to `"1.1.0"`; component `CHANGELOG.md` `## [1.1.0] - 2026-12-13` with one line per item (**Structure**, **Drops**, **Pace**, **Debug overlay**); matching root `CHANGELOG.md` line under a `## 2026-12-13` heading.
- [ ] **Step 4: Run** `./Scripts/build.sh` — expect `BUILD SUCCEEDED`.
- [ ] **Step 5: Commit** `docs(foo_vis_milkdrop): structure following notes, developer tool, 1.1.0`. Do not merge or push: releasing happens when the user merges to `main`.
