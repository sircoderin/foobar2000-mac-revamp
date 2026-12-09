# foobar2000 Mac Revamp

A Spotify-style makeover of foobar2000 v2 on macOS, in five components.

![Library Shell with Album Grid and Player Bar in foobar2000 on macOS](docs/screenshots/main-window.png)

| Component | What it does |
|-----------|--------------|
| **Library Shell** | Sidebar with your playlists and artists, album, playlist, artist and Now Playing pages, back/forward navigation |
| **Player Bar** | Now Playing bar with transport controls, progress, volume and Up Next queue; resumes playback after a restart |
| **Album Grid** | Cover grid of your library, with search; hosted by Library Shell or used on its own |
| **MilkDrop Visualizer** | MilkDrop presets as a layout element or a window (Apple Silicon only); ships without presets, see [its README](components/foo_vis_milkdrop/README.md#presets) |
| **Bandcamp** | Your Bandcamp collection as albums you can stream and browse |

## Components

### Library Shell
![Library Shell artist page](docs/screenshots/library-shell.png)

A sidebar and main page that turn foobar2000 into a library browser. Needs Album Grid for its album and artist pages.

- **Your Library sidebar**: Playlists and artists with a filter, plus covers and song counts.
- **Pages**: Album, playlist, artist (photo, Play and Shuffle) and Now Playing, with a full screen mode.
- **Navigation**: Back and forward between pages, with ⌘[ and ⌘].
- **Optional pages**: A Bandcamp page with Bandcamp installed, a Visualizer page (⌥⌘V) with MilkDrop Visualizer.

### Player Bar
![Player Bar with the Up Next queue open](docs/screenshots/player-bar.png)

A Now Playing bar for the bottom of the window.

- **Controls**: Play, previous, next, shuffle, repeat, seek and volume, with keyboard shortcuts.
- **Up Next**: A queue popover where you reorder, remove and clear; drop tracks on the bar to queue them.
- **Resume after restart**: The playing track comes back paused at its position, with the queue.
- **Background spectrum**: An optional analyser behind the bar, off by default.

### Album Grid
A cover grid of your library, shown on its own or inside Library Shell (pictured at the top of this page).

- **Search**: Filters as you type; ⌘F or ⌘L focuses it in Library Shell.
- **Play and queue**: Enter plays, Q adds to the queue; the context menu has Play Next and Add to Playlist.
- **Bandcamp albums**: With Bandcamp installed, purchases show with a cloud or download marker.

### MilkDrop Visualizer
![MilkDrop Visualizer as a Library Shell page](docs/screenshots/milkdrop-visualizer.png)

MilkDrop visuals driven by the music that is playing. Apple Silicon only; ships without presets (see [setup](components/foo_vis_milkdrop/README.md#presets)).

- **Where it shows**: As a layout panel, a Library Shell page, or a standalone window (⇧⌥⌘V) that can go full screen.
- **Preset keys**: → next, ← previous, R random, L lock the current preset.
- **Similar presets**: Stays within the current preset's folder before moving on.

### Bandcamp
![Bandcamp collection in Library Shell](docs/screenshots/bandcamp.png)

Your Bandcamp collection inside foobar2000. Needs a Bandcamp account.

- **Streaming**: Stream your purchases, with the next song preloaded.
- **Local files first**: A purchased song you already own plays from your library.
- **Wishlist**: Your public wishlist is listed and streamable; no login needed for it.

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
