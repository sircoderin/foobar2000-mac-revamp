# MilkDrop Visualizer 1.2.0: listen to an input device when foobar2000 is idle

## Intent

Music played in other apps, such as Spotify or SoundCloud in Brave, should drive the
visualizer too. Those apps reach the visualizer through BlackHole: the Mac's output goes
to a Multi-Output Device (speakers plus BlackHole 2ch), and the visualizer listens to
BlackHole as an input device. foobar2000 playback keeps priority and keeps its
music-following.

## Goals

- One setting, "When foobar2000 isn't playing, listen to": Nothing (default) or one
  input device. Chosen once; no switching back and forth (user's decision).
- While foobar2000 plays, the visualizer uses foobar2000's audio and follows the
  structure exactly as in 1.1.1. If both play, foobar2000 wins.
- While foobar2000 is paused or stopped and a device is chosen, the device's audio
  drives the visualizer, with presets on the timer and beat settings.

## Non-goals

- Live structure following (beat, phrase and drop detection with no lookahead). A
  separate, later project; Spotify and SoundCloud play ordinary tracks, so the timer is
  enough for now (user's decision).
- Recording other apps' sound directly (Core Audio process taps). foobar2000's
  Info.plist declares microphone use only, not system audio capture, and a component
  cannot add that, so the visualizer listens through a microphone-type input.
- Setting up BlackHole or the Multi-Output Device for the user. The README explains it.

## Approaches

1. Manual switch between "foobar2000 playback" and a device. Simple, but foobar2000
   tracks lose music-following when the user forgets to switch back.
2. Automatic (chosen by the user): the device is used only while foobar2000 is not
   playing. Never needs switching; foobar2000 tracks always get the full follower.

## Behaviour

- **Where the choice lives:**
  - A menu button next to "Open in Window", shown like it only while the pointer is
    over the visualizer, in the panel and in the standalone window. Its title shows the
    current choice, for example "Listen: BlackHole 2ch ▾" or "Listen: Nothing ▾".
  - The menu lists "When foobar2000 isn't playing, listen to:" as a disabled heading,
    then Nothing, then every input device by name, with a check on the current one.
  - The same choice as a popup row at the top of the Preferences page. Both change one
    stored setting, remembered across restarts.
- **Opening the device:** only while foobar2000 is paused or stopped, a device is
  chosen and the visualizer has an active, visible view. It closes as soon as
  foobar2000 starts playing, or the view goes away, so the macOS microphone indicator
  shows only while the device is actually in use.
- **Drawing:** while the device is the source, the visualizer animates while the
  input carries sound, and settles and freezes after the input has been silent for a
  few seconds, the same way it does now after foobar2000 stops. Silence: the input's
  level stays below a floor (my call: about -60 dBFS).
- **Presets:** on the timer and beat settings, like an internet radio stream. The D
  overlay shows "Timer: input device" and a "Source: BlackHole 2ch" line.
- **Device gone** (BlackHole uninstalled, USB mic unplugged): the setting is kept,
  the menu shows the device as unavailable, nothing is opened, and the console says so
  once. When the device comes back it is used again.
- **Microphone permission:** macOS asks once, the first time the device is opened. If
  access is denied, nothing is opened, the menu shows "Microphone access is off" with a
  way to open the Privacy settings, and the console says so once.

## Constraints

- Apple Silicon, foobar2000 v2 for Mac; the component cannot change foobar2000's
  Info.plist or entitlements (it has microphone use and the audio-input entitlement).
- Build only through `Scripts/build.sh`; testable logic goes in `src/Core/` with tests
  in `Tests/`, as the rest of the component does.
- Released as 1.2.0 (a new feature): version, both changelogs, component README.

## Left to the builder

- How audio is captured (my call: a Core Audio HAL input unit on the chosen device),
  stored by the device's unique ID, shown by its name.
- The silence floor and how long silence lasts before settling, within the behaviour
  above.
- How the source choice is wired between the coordinator, the view and the follower.
