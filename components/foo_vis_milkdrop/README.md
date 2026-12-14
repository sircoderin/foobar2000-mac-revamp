# MilkDrop Visualizer (foo_vis_milkdrop)

Part of [foobar2000-mac-revamp](https://github.com/sircoderin/foobar2000-mac-revamp).

**[Changelog](CHANGELOG.md)**

---

MilkDrop visualizer for foobar2000 macOS. It renders MilkDrop presets with the bundled libprojectM 4.1.8, driven by the music that is playing. It needs an Apple Silicon Mac.

## Presets

MilkDrop Visualizer ships without presets. A good collection:

1. Open https://github.com/projectM-visualizer/presets-cream-of-the-crop and choose Code → Download ZIP.
2. Unzip it into the preset folder, keeping the subfolders.
3. Many presets (about 1 in 5 in that pack) draw with image textures and show black or very dark without them. Download https://github.com/projectM-visualizer/presets-milkdrop-texture-pack the same way and put its `textures` folder inside the preset folder (any subfolder works; it is searched recursively). It covers about 80% of them; the rest use textures from individual authors that aren't in any common pack. Presets whose textures are still missing are skipped automatically (the console says how many); add the images and restart to bring them back.

The default folder is `~/Library/foobar2000-v2/milkdrop-presets/` (created on first use). Change it in Preferences → MilkDrop Visualizer, which also sets auto-advance (5-300 s), its random extra, shuffle, beat changes and blend length.

With "Keep to similar presets" on (default), timer and key changes stay within the current preset's folder (its style in packs sorted like cream-of-the-crop) until all of it has been shown, then move to a sibling folder in the same category before another one.

Experimental: set "Similar by" to "Preset settings" to instead pick, at random, one of the 5 unshown presets whose base settings (motion, echo, colours, wave style, custom shapes/waves, shaders) are closest to the current one; folders are used until those settings have been read in the background.

Presets already shown are remembered across restarts (`~/Library/foobar2000-v2/milkdrop-shown.bin`), so similar and shuffle changes keep going through unseen ones until the whole pack has been shown; changing the preset folder starts fresh. Each launch also starts with an unseen preset: a random one with shuffle on, otherwise the next one in order.

## Transitions

- **Timing**: when a track's structure can't be followed (see below), like MilkDrop 2 a change is due after the auto-advance interval (default 16 s) plus a random extra of up to 10 s, drawn again for each preset (0-30 s in Preferences).
- **Beat changes**: on by default. Auto-advance decides when a change is due; the first strong beat after that starts the blend, and if none comes it changes 5 seconds later anyway (like MilkDrop).
- **Blending**: every automatic change except the punch on a drop blends over the blend length (default 5 s, 1-10 s), using soft blend, warp or zoom-blur transitions only. The track-start, intro and outro blends of structure following last 8 s. MilkDrop used 2.7 s; set Blend there for its feel. Changes from → ← R blend over 1.7 s (MilkDrop's user blend).
- **Handover**: when rendering moves to another view (window closed, "Show Here"), it continues from the preset that was showing.

### Following the music's structure

When a track starts, the visualizer reads the whole file in the background (about a second or two) and maps its bars, kick, pauses, drops, texture changes, intro and outro. Preset changes then follow the music instead of the timer:

- **Track start**: a long blend into a new top-level preset category (Fractal, Hypnotic and so on in cream-of-the-crop).
- **Drops**: where the kick returns after a pause and a kick section of 16 or more bars starts, the preset changes with a short punch (a quick zoom and brightening) that lands on the kick. Short kick teases do not count.
- **Long kick stretches**: changes on 8-bar phrase boundaries when the sound changes (leads, hats, acid lines, or the mix opening up), otherwise after a set number of bars; never sooner than 8 bars after the last change.
- **Intro and outro**: calm, long blends on 32-bar boundaries only.
- **Pauses** of 4 or more bars dim the picture gradually.
- **Preset choice**: within a track, each change picks another preset of the same category, preferably from another subfolder.

Settings, in Preferences → MilkDrop Visualizer:

- **Follow the music's structure**: on by default. Off brings back the timer for every track.
- **Pace**: Calmer, Default or Busier: at most 64, 32 or 16 bars between changes in long kick stretches.
- **Flash on the biggest drop**: one short white flash on the track's biggest drop, at most once per track. It never flashes while macOS's "Dim flashing lights" (Accessibility → Display) is on; that setting does not turn off the drop punch.

The timer (auto-advance, random extra, shuffle, similar presets, beat changes) still runs for internet radio and other streams of unknown length, files longer than 20 minutes (DJ mixes, live sets), tracks without a steady kick (ambient, jazz), and when a track can't be read. Its settings sit under "When the structure can't be followed:" in Preferences. L still blocks every automatic change, and → ← R still change presets by hand.

Presets that stay too slow to draw (over 12 ms a frame for 2 s) are skipped from then on and remembered; "Forget slow presets (N)" in Preferences brings them back. Press D in the visualizer to show the debug overlay: the bar, its place in the 16-bar phrase, kick on or off, the next drop, the reason for the last change, the pace and the last preset load time, or why the timer is running.

## Listening to other apps

While foobar2000 is paused or stopped, the visualizer can listen to an input device instead, so music from Spotify, a browser (SoundCloud, YouTube) or any other app drives it. foobar2000 playback always wins: as soon as it plays, the visualizer goes back to it and follows the structure again.

Other apps reach the visualizer through [BlackHole](https://github.com/ExistentialAudio/BlackHole), a free virtual audio device:

1. Install BlackHole 2ch.
2. In Audio MIDI Setup, click **+** and create a Multi-Output Device with your speakers and BlackHole 2ch (speakers first, Drift Correction on BlackHole).
3. Set the Mac's sound output to that Multi-Output Device (System Settings ▸ Sound). The volume keys don't work on it; use the app's own volume control.
4. Hover over the visualizer and choose **BlackHole 2ch** from the **Listen:** button at the bottom right, or in Preferences under "When foobar2000 isn't playing, listen to:".

The first time, macOS asks once to allow microphone access for foobar2000; macOS shows its microphone indicator while the visualizer is listening, which is only while foobar2000 isn't playing. Other apps' audio comes without a file to read ahead, so presets change on the timer and beat settings, the way they do for internet radio; D shows "Timer: input device" and the source. The visualizer freezes as usual when the input has been silent for a few seconds. If the device disappears (unplugged or uninstalled), the menu marks it unavailable and it is used again when it returns.

## Where it shows

- **Panel**: the "MilkDrop Visualizer" layout element.
- **Library Shell**: ⌥⌘V opens the Visualizer page.
- **Window**: ⇧⌥⌘V in Library Shell or View → "Visualizer Window" opens a standalone window. It can go full screen (Esc leaves full screen, ⌘W closes) and reopens where it was last placed.

Only one copy renders at a time: the window while it is open, otherwise the most recently shown panel or page. The others show a message with a button to bring rendering there. Panels show "Open in Window" at the bottom right while the pointer is over them, next to the "Listen:" button.

## Keys

When the visualizer has focus (click it to focus):

| Key | Action |
|-----|--------|
| → | Next preset |
| ← | Previous preset |
| R | Random preset |
| L | Lock or unlock the current preset |
| D | Show or hide the debug overlay |
| M | Mark the current playback position as a drop (for tuning, see `docs/music-structure-analysis.md`) |

## Rendering

- Rendering stops while the visualizer is hidden, minimised or covered.
- On pause or stop the visuals settle for about 3 seconds, then freeze dimmed.

## Requirements

- foobar2000 v2.x for macOS
- macOS 12.0 or later

## Building

Needs CMake (`brew install cmake`). `Scripts/build_projectm.sh` (run by the build) downloads the projectM 4.1.8 release tarball once and builds it into `third_party/install` for the host architecture; later builds are offline. Patches in `patches/` are applied to the unpacked sources before building; changing them triggers a rebuild.

```bash
./Scripts/build.sh --regenerate --install
```

The component bundles `libprojectM-4.dylib` in `Contents/Frameworks`.

## License

MilkDrop Visualizer is MIT licensed. libprojectM is LGPL 2.1; its licence ships as `Resources/projectM-LICENSE.txt`.

Modified libprojectM files (LGPL 2.1 §2): `src/libprojectM/ProjectM.cpp` — `RenderFrame` draws its final image into the framebuffer bound by the caller instead of framebuffer 0, so it can render into a `CAOpenGLLayer`. The change is `patches/projectm-4.1.8-target-framebuffer.patch`. `src/libprojectM/Renderer/TransitionShaderManager.cpp` and `.hpp` — only the SimpleBlend, Warp and ZoomBlur transition shaders are offered for random transitions, and a drop punch transition shader is compiled separately. The punch shader is a new file, `src/libprojectM/Renderer/TransitionShaders/TransitionShaderBuiltInPunchGlsl330.frag`, embedded through `src/libprojectM/Renderer/CMakeLists.txt`. Two added API functions, `projectm_mv_set_next_transition_punch` (use the punch for the next soft transition) and `projectm_mv_has_punch_transition` (whether it compiled), are declared in `src/api/include/projectM-4/parameters.h` and implemented in `src/libprojectM/ProjectMCWrapper.cpp`, `src/libprojectM/ProjectM.cpp` and `src/libprojectM/ProjectM.hpp`. All of this is `patches/projectm-4.1.8-soft-transitions.patch`.
