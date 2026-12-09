# foo_player_bar

Part of [foobar2000-mac-revamp](https://github.com/sircoderin/foobar2000-mac-revamp).

Now Playing bar with transport controls, progress/seek, volume, and quick queue-drop behavior.

## Usage

Add **Player Bar** to your layout (Layout Editor).

Accepted layout names:
- `Player Bar` (recommended)
- `player_bar`

## Controls & Shortcut

- **Space** — play/pause
- **Prev / Play-Pause / Next / Stop** — transport control
- **Shuffle** — toggles shuffle tracks on/off
- **Repeat** — cycles: off → repeat playlist → repeat track → off
- **Progress bar** — seek within current track
- **Volume slider / Mute** — output volume control

## Important Behavior

- Selection-aware: when nothing is playing, Player Bar can show the currently selected track.
- Drop tracks/files onto the panel to add them to active playlist + playback queue.
- If queue is empty and nothing is playing, dropping tracks can auto-start playback.
- Works with internal drag from Library Shell / Album Grid / SimPlaylist and with Finder file drops.
- **Resume after restart**: after foobar2000 restarts, the track that was playing comes back paused at its position, with the playback queue and the playlist playback continues in. Queue Manager is no longer needed for this and should be removed (while it is installed, Player Bar leaves resume to it). Details: [docs/player-bar-resume.md](../../docs/player-bar-resume.md).

## Changelog

- [CHANGELOG.md](CHANGELOG.md)
