# foobar2000 Mac Revamp

A Spotify-style makeover of foobar2000 v2 on macOS, in five components.

<!-- ![Screenshot](docs/screenshot.png) -->

| Component | What it does |
|-----------|--------------|
| **Library Shell** | Sidebar with your playlists and artists, album, playlist, artist and Now Playing pages, back/forward navigation |
| **Player Bar** | Now Playing bar with transport controls, progress, volume and Up Next queue; resumes playback after a restart |
| **Album Grid** | Cover grid of your library, with search; hosted by Library Shell or used on its own |
| **MilkDrop Visualizer** | MilkDrop presets as a layout element or a window (Apple Silicon only); ships without presets, see [its README](components/foo_vis_milkdrop/README.md#presets) |
| **Bandcamp** | Your Bandcamp collection as albums you can stream and browse |

## Requirements

- macOS 12 or newer
- foobar2000 v2 for Mac
- An Apple Silicon Mac. MilkDrop Visualizer runs only on Apple Silicon; the other four are universal builds that also run on Intel

## Install

Download the `.fb2k-component` files you want from the [latest release](https://github.com/sircoderin/foobar2000-mac-revamp/releases/latest). The core set is Library Shell, Album Grid and Player Bar (Library Shell's Albums page and every artist page are hosted Album Grid instances). MilkDrop Visualizer and Bandcamp are optional.

> The components are ad-hoc signed and not notarized by Apple.

1. Open foobar2000 and go to Preferences, then Components.
2. Use the install button there and choose a downloaded `.fb2k-component` file. Repeat for each component.
3. Restart foobar2000 when it asks (newly installed components load only after a restart).

### Apply the layout

The release also has `foobar2000-mac-revamp-layout.txt`: Library Shell above Player Bar (the same file is in this repo as `layouts/foobar2000-mac-revamp-layout.txt`).

1. Quit foobar2000.
2. Back up `~/Library/foobar2000-v2/UI-Layout.txt` (for example copy it to `UI-Layout.txt.bak`).
3. Replace it with the downloaded layout file, named `UI-Layout.txt`.
4. Start foobar2000. In the Playback menu, turn off **Playback follows cursor**, so playback comes from Now Playing.

To place elements by hand instead, use foobar2000's **Edit Layout ...** command, and add `library_shell`, `player_bar`, `album_grid` or `milkdrop_visualizer` (the display names work too).

See [docs/library-shell.md](docs/library-shell.md) for the pages and shortcuts.

## Optional setup

- **Artist photos**: Library Shell sends artist names (never track or album titles) to SoundCloud and Deezer to fetch artist photos; this happens by default. Spotify artist search is off unless you enable it below. See the privacy notes in [docs/library-shell.md](docs/library-shell.md).
- **Resume after restart**: Player Bar restores your playing track, position and queue; it steps aside while Queue Manager is installed.
- **Bandcamp**: sign in under Preferences, Tools, Bandcamp.
- **Spotify artist search** (extra artist photos): add your Spotify API keys under Preferences, Display, Library Shell, and tick "Also use Spotify search".

## Building and contributing

See [BUILDING.md](BUILDING.md) and [CONTRIBUTING.md](CONTRIBUTING.md). Changes are listed in [CHANGELOG.md](CHANGELOG.md).

## Credits

Builds on Jenda Legenda's [fb2k-components-mac-suite](https://github.com/JendaT/fb2k-components-mac-suite) (MIT).

## Licence

MIT, see [LICENSE](LICENSE). The MilkDrop Visualizer package bundles libprojectM under LGPL-2.1; its licence ships inside the package as `Resources/projectM-LICENSE.txt`.
