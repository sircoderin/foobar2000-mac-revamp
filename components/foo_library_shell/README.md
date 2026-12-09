# foo_library_shell

Part of [foobar2000-mac-revamp](https://github.com/sircoderin/foobar2000-mac-revamp).

**[Changelog](CHANGELOG.md)**

---

Library Shell for foobar2000 macOS: a "Your Library" sidebar with playlists and artists, a hosted Album Grid page, the shell's own playlist, album and artist pages (artist photos from SoundCloud, Spotify and Deezer), and back/forward navigation. Recommended layout, shortcuts and privacy notes: [docs/library-shell.md](../../docs/library-shell.md).

## Usage

Add **Library Shell** to your layout (Layout Editor).

Accepted layout names:
- `Library Shell` (recommended)
- `library_shell`

## Requirements

- foobar2000 v2.x for macOS
- macOS 12.0 or later
- Album Grid installed (otherwise a placeholder is shown)
- Player Bar recommended (Up Next popover)

## Building

```bash
./Scripts/build.sh --regenerate
```
