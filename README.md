# foobar2000 Mac Revamp

A Spotify-style makeover of foobar2000 v2 on macOS, in five components.

![Library Shell with Album Grid and Player Bar in foobar2000 on macOS](docs/screenshots/main-window.png)

## Components

### Library Shell
![Library Shell artist page](docs/screenshots/library-shell.png)

The main window: a "Your Library" sidebar beside a page area with back and forward navigation. Needs Album Grid.

- **Sidebar**: Albums at the top, then your playlists and artists, with a filter and a search.
- **Pages**: Albums, a single album, a playlist, an artist (photo, Play and Shuffle) and Now Playing, which can go full screen.
- **Keyboard**: ⌘[ and ⌘] go back and forward, ⌘1 opens Albums, ⌘F searches, ⌘N makes a new playlist.
- **With the other components**: Bandcamp adds Bandcamp, Wishlist and record-label pages; MilkDrop Visualizer adds a Visualizer page (⌥⌘V).

### Player Bar
![Player Bar with the Up Next queue open](docs/screenshots/player-bar.png)

The playback bar along the bottom of the window.

- **Controls**: Play/pause, previous, next, shuffle, repeat, seek and volume, with keyboard shortcuts.
- **Up Next**: A queue you can reorder, remove from and clear; drop tracks on the bar to queue them.
- **Resume after restart**: The track you were playing comes back paused at the same position, with its queue. If Queue Manager is installed, Player Bar leaves this to it.
- **Background spectrum**: An optional analyser behind the bar, off by default.

### Album Grid
The cover grid behind Library Shell's Albums, artist and Bandcamp pages (pictured at the top). It also works as a panel on its own.

- **Search**: Filters as you type.
- **Play and queue**: Double-click or Enter plays, Q queues; the right-click menu has Play Next, Add to Queue and Add to Playlist.
- **Bandcamp albums**: On the Bandcamp page, albums already on your Mac are marked in green; elsewhere a cloud marks albums with streamed songs.

### MilkDrop Visualizer
![MilkDrop Visualizer as a Library Shell page](docs/screenshots/milkdrop-visualizer.png)

MilkDrop visuals that react to the music. Needs Apple Silicon. Presets are not included; see [where to get them](components/foo_vis_milkdrop/README.md#presets).

- **Where it shows**: A Library Shell page, a layout panel, or its own window (⇧⌥⌘V) that can go full screen.
- **Preset keys**: → next, ← previous, R random, L lock.
- **Similar presets**: Goes through one preset folder before moving to a related one, and remembers what it has already shown.

### Bandcamp
![Bandcamp collection in Library Shell](docs/screenshots/bandcamp.png)

Your Bandcamp purchases and wishlist inside foobar2000.

- **Streaming**: Sign in to stream your purchases; the next song is preloaded.
- **Local files first**: A purchase you already have in your library plays from your files.
- **Wishlist**: Lists and streams your public wishlist, no sign-in needed.
- **Labels**: The record labels of your purchases and wishlist get a sidebar filter and their own pages in Library Shell.

## Requirements

- An Apple Silicon Mac with macOS 12 or newer
- foobar2000 v2 for Mac

Library Shell, Player Bar, Album Grid and Bandcamp are universal builds and may also run on Intel Macs (untested). MilkDrop Visualizer needs Apple Silicon.

## Install

Download the `.fb2k-component` files you want from the [latest release](https://github.com/sircoderin/foobar2000-mac-revamp/releases/latest). You need Library Shell, Album Grid and Player Bar; MilkDrop Visualizer and Bandcamp are optional.

> The components are ad-hoc signed and not notarized by Apple.

1. Open foobar2000 and go to Preferences, then Components.
2. Use the install button there and choose a downloaded `.fb2k-component` file. Repeat for each component.
3. Restart foobar2000 when it asks (newly installed components load only after a restart).

### Apply the layout

The release also has `foobar2000-mac-revamp-layout.txt`: Library Shell above Player Bar (the same file is in this repo as `layouts/foobar2000-mac-revamp-layout.txt`).

1. Quit foobar2000.
2. Back up `~/Library/foobar2000-v2/UI-Layout.txt` (for example copy it to `UI-Layout.txt.bak`).
3. Replace it with the downloaded layout file, named `UI-Layout.txt`.
4. Start foobar2000. In the Playback menu, turn off **Playback follows cursor**; with it on, foobar2000 plays from the focused playlist instead of Now Playing.

To place elements by hand instead, use foobar2000's **Edit Layout ...** command, and add `library_shell`, `player_bar`, `album_grid` or `milkdrop_visualizer` (the display names work too).

See [docs/library-shell.md](docs/library-shell.md) for every page and shortcut.

## Settings and privacy

- **Artist photos**: Library Shell looks up artist photos on SoundCloud and Deezer by default, sending only artist names (never track or album titles). For more photos, add your Spotify API keys under Preferences, Display, Library Shell, and tick "Also use Spotify search". Details are in the privacy notes of [docs/library-shell.md](docs/library-shell.md).
- **Bandcamp sign-in**: Preferences, Tools, Bandcamp.

## Reporting problems

[Open an issue](https://github.com/sircoderin/foobar2000-mac-revamp/issues/new/choose) to report a bug or suggest a feature. Report security problems privately instead: see [SECURITY.md](SECURITY.md).

## Building and contributing

See [BUILDING.md](BUILDING.md) and [CONTRIBUTING.md](CONTRIBUTING.md). Changes are listed in [CHANGELOG.md](CHANGELOG.md).

## Credits

Builds on Jenda Legenda's [fb2k-components-mac-suite](https://github.com/JendaT/fb2k-components-mac-suite) (MIT).

## Licence

MIT, see [LICENSE](LICENSE). The MilkDrop Visualizer package bundles libprojectM under LGPL-2.1; its licence ships inside the package as `Resources/projectM-LICENSE.txt`.
