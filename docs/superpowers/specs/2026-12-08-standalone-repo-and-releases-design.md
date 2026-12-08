# Standalone repo, renamed components and automatic releases: design

## Intent
The user's five foobar2000 components (today ShellVanced, PlayVanced, AlbumViewVanced, MilkVanced and Bandcamp)
are going public, for people on the internet with Apple Silicon Macs. Today they sit in a fork of Jenda Legenda's
suite, among about 25 upstream components. They carry his initials (`foo_jl_`) and a "Vanced" suffix that points
to the dead YouTube Vanced. Their About pages name Jenda as author and link to his repo and Ko-fi.

The goal is a repo of their own, with plain descriptive names, as foobar2000 components usually have. Every merge
to `main` is built and tested on GitHub, and a version bump publishes a release on its own. Strangers then get
one release page with every file, plus a README that gets them installed. The user's own setup keeps every
setting through the switch.

## Goals
- A new public repo, `sircoderin/foobar2000-mac-shell`, holds only the five components and what they need,
  together with their git history.
- The new names (user's decision, see the table in Design) are used everywhere a user can see or that data is
  saved under. GUIDs do not change.
- The About pages link to the new repo and credit Jenda's suite, whose shared code and build tooling this
  builds on (MIT). They name no author: the user doesn't want to be named for now (user's decision).
- The user's real name and email appear nowhere in the new repo, its commits included. Only the GitHub
  username `sircoderin` shows.
- After the switch, the user's foobar2000 keeps all of its state: the resume state, the sidebar and last page,
  Bandcamp login, catalogue and wishlist, the Spotify keys, cached artist photos, MilkDrop presets and the
  layout.
- Every push to `main` builds and tests all five components on GitHub. If any component's version has not
  been released yet, a release is published.
- A stranger can install everything from the release page by following a few README steps.

## Non-goals
- Code signing and notarisation (there is no Apple Developer account).
- An Intel build of MilkDrop Visualizer. The other four build universal already.
- Jenda's other components, taking in his later changes, and staying compatible with the old fork.
- A listing on foobar2000.org (the user may do this later).
- Changes to the old fork repo. It stays as it is; archiving it is the user's call, later.

## Anti-goals
- The user loses any saved state in the switch.
- A release containing a component whose tests failed. A partly published release, such as tags pushed but
  no release page, or a page missing a file.
- Old names showing where a user looks: About, Preferences, layout names, console lines, file names, the
  release page.
- Hiding that the work builds on Jenda's suite, or looking like his work.
- Secrets in the repo or in CI logs. The build needs none.
- The user's personal email in any commit of the new repo.

## Constraints
- Source paths depend on folder depth (`../../../shared`, `../../SDK-2025-03-07`). The new repo keeps
  `<folder>/<component>/`, `shared/` and the SDK at the repo root.
- The foobar2000 SDK stays out of git. CI downloads `https://www.foobar2000.org/downloads/SDK-2025-03-07.7z`.
- GitHub runners: `macos-26` is Apple Silicon with Xcode 26.x (`macos-14` was retired on 2026-11-02). The
  user builds with Xcode 27.2. Runners are free for public repos.
- Project rules carry over: build only through each component's `Scripts/build.sh`; unit tests gate the
  build; merges to `main` are fast-forward only.

## Approaches
Repo:
1. **New repo, with the five components' history filtered out of the fork (chosen).** It keeps who wrote
   what, including Jenda's history on the shared files. Strangers see only this project. The user agreed to
   go ahead with a new repo.
2. New repo, starting from a single commit. Simplest, but the history goes, and with it the record of what
   came from Jenda.
3. Rename the fork in place. Nothing moves, but strangers land among 25 upstream components, upstream's
   README and GitHub's "forked from" banner.

Releases:
1. **One release per push that bumps any version, with all five component files attached (chosen, my call).**
   One "latest" page holds everything a stranger needs, and each component's version is recorded in its own tag.
2. One release per component, plus a release for the whole set. Same files, but the release list fills up
   with near-duplicates, and strangers have to work out which one to take.
3. A release on every push, even with no version change. Two releases could then carry the same versions;
   rejected. Every push is still built and tested.

## Design

### 1. The new repo
- **Repo:** `sircoderin/foobar2000-mac-shell`, public, MIT. Created with `gh` only once the user okays that
  step.
- **Source:** a fresh clone of the fork at `development`. First check that `main` has nothing `development`
  lacks.
- **Filtering:** `git filter-repo` keeps:
  - the five component folders
  - the shared files they use: `ArtistNames.h`, `common_about.h`, `jl_remote_albums_api.h`,
    `PreferencesCommon.h`, `UIStyles.h`, `UpNext.h`, `UpNextCore.h`, `ShortcutHints.h`,
    `ShortcutHintCore.h`, `version.h`, `sdk_config.rb`, `scripts/lib.sh`, `scripts/run_tests.sh`,
    `Tests/TestHarness.h`, `Tests/ArtistNamesTests.cpp`, `Tests/UpNextCoreTests.cpp`
  - `LICENSE`
  - the docs about these components: `docs/shellvanced.md`, `docs/playvanced-resume.md`,
    `docs/testable-core-pattern.md`, `docs/hosting-ui-elements.md`, the specs and plans for the shell,
    playlist page, now-playing view, MilkDrop, Bandcamp, wishlist and resume, and this design
  - the BACKLOG items about the five
- **Commit identity:** the same `git filter-repo` run rewrites every commit by the user (author and
  committer, both spellings: `sircoderin` and `OLD_NAME`) to `sircoderin
  <ID+sircoderin@users.noreply.github.com>`. That is GitHub's private address for the account (the ID comes
  from `gh api user`), and GitHub still links those commits to the account. Jenda's commits keep his identity.
  The new clone's local git config uses the private address. A check before the first push: no commit in the
  repo contains the old address.
- **Tags and paths:** all tags are dropped. Path renames happen afterwards as ordinary commits (`git mv`), so
  `git log --follow` still works.
- **Layout:**
  - `components/<file name>/`, e.g. `components/foo_library_shell/`. This is the same depth as
    `extensions/…_mac/` today.
  - `shared/`
  - `Scripts/` for the CI and release scripts
  - `.github/workflows/`
  - the SDK at `SDK-2025-03-07/`, gitignored
  - new root files: `README.md`, `BUILDING.md`, `CHANGELOG.md`, `CONTRIBUTING.md`, `CLAUDE.md` (adapted from
    today's: component folders, build scripts, the release rule, the worktree-safety rules), `.gitignore`
- **Dead references removed:** the shell's unused SimPlaylist page host (no callers) and its "Install
  SimPlaylist" placeholder go. Two things stay in Player Bar: the Queue Manager GUID check and the one-time
  import of Queue Manager's saved state. Both concern Jenda's real Queue Manager, which strangers may have
  installed.

### 2. Names
| Now | Component file | Display and Preferences page | Layout name | Settings prefix |
|---|---|---|---|---|
| ShellVanced | `foo_library_shell` | Library Shell | `library_shell` | `foo_library_shell.` |
| PlayVanced | `foo_player_bar` | Player Bar | `player_bar` | `foo_player_bar.` |
| AlbumViewVanced | `foo_album_grid` | Album Grid | `album_grid` | `foo_album_grid.` |
| MilkVanced | `foo_vis_milkdrop` | MilkDrop Visualizer | `milkdrop_visualizer` | `foo_vis_milkdrop.` |
| Bandcamp | `foo_bandcamp` | Bandcamp | (no element) | `foo_bandcamp.` |

All names are the user's decisions. "Library Shell" was chosen over plain "Shell", so it isn't mistaken for
Jenda's "JL Shell".

- **Layout names:** `match_name` accepts the display name and the layout name. The old "Vanced" names are
  dropped, because the user's layout file is migrated (section 5).
- **Names that follow the file name:**
  - bundle IDs: `com.foobar2000.foo-library-shell` and so on (the existing pattern without `jl`)
  - Keychain services: `foo_library_shell.spotify` and `foo_bandcamp`
  - folders: `~/Library/Application Support/<file name>/` and `~/Library/Caches/<file name>/`
  - MilkDrop files in the profile folder: `milkdrop-presets/` and `milkdrop-shown.bin`
  - drag types: `com.foobar2000.album-grid.albums` and `com.foobar2000.player-bar.upnext.rows`
  - version macros: `LIBRARY_SHELL_VERSION` and so on, plus their `sdk_config.rb` keys
  - Bandcamp's music-server client name (`c=`) and User-Agent: `foo_bandcamp`. This is a free-form label.
- **Visible text:**
  - console prefixes: `[Library Shell]`, `[Player Bar]`, `[Album Grid]`, `[MilkDrop Visualizer]`;
    Bandcamp keeps `Bandcamp: `
  - placeholders: "Install Album Grid to use this section" and "Install MilkDrop Visualizer…"
  - the MilkDrop window's saved position is stored under `MilkDropVisualizerWindow`. It resets once, which is
    accepted.
- **Source file and class names that spell out an old name:** these 14 files (`ShellVancedController`,
  `PlayVanced*`, `AlbumViewVanced*`) are renamed: `LibraryShellController`, `PlayerBar*`, `AlbumGrid*`. The
  shell's `NSClassFromString` lookup changes in the same commit. Two-letter class prefixes (SV, PV, AV, MV,
  BC) stay.
- **Unchanged:**
  - every GUID: elements, Preferences pages, the Bandcamp input, the remote-albums services, the menu command
    and the Queue Manager check
  - the generic `fb2k.*` notification names
  - `com.foobar2000.simplaylist.rows`
- **Done check:** a case-insensitive search for `vanced` and `foo_jl` finds only:
  - the migration script
  - CHANGELOG "renamed from" lines
  - `foo_jl_queue_manager` (Jenda's real component)
  - the credit lines

### 3. About pages and licence
- `shared/common_about.h`: the macros lose their `JL_` prefix. There is no author line and no support link
  (user's decision). Source: the new repo. A line credits "Jenda Legenda's fb2k-components-mac-suite (MIT)".
- `LICENSE`: Jenda's copyright line stays. "Copyright (c) 2026 foobar2000-mac-shell contributors" is added,
  so the licence clearly covers the new code without naming anyone (my call).
- README: a Credits section that names Jenda's suite. Nobody else is named.

### 4. Versions
- All five start at 1.0.0 under their new names (my call); none has been released under any name. Each
  component CHANGELOG opens with a `## [1.0.0] - <date>` section saying what the component does and its
  former name. The older entries stay below, under a "Before the rename" heading.
- The build-number formula (`get_build_number` in `shared/sdk_config.rb`) gives -8 for every 0.x version.
  Replace it with one that is always positive and grows with the version.

### 5. Moving the user's setup over (one-off)
`Scripts/migrate_from_fork.sh`, run once with foobar2000 quit. I run it together with the user, after asking.
- **Before anything:** it refuses to run while foobar2000 is running. It backs up `config.sqlite` and
  `UI-Layout.txt` with a timestamp.
- **Copies, never moves or deletes,** old to new:
  - rows in all four config tables (`configStrings`, `configInts`, `configReals`, `configBlobs`; `name` is the
    primary key). A row is skipped if the new key already exists, so the script is safe to re-run. Old
    folder paths inside copied text values are rewritten.
  - element names in `UI-Layout.txt` (today `ShellVanced` and `playvanced`)
  - the Application Support and Caches folders (the shell and Bandcamp have both)
  - the MilkDrop presets folder and its shown-list file
  - Keychain items: Spotify client id and secret; Bandcamp username and password. macOS asks the user to
    allow each read. Secrets are never printed. Any item that fails is listed, so the user can re-enter it in
    Preferences.
- **Components:** the five old components move from `user-components/` to a dated folder under
  `user-components-disabled/`, and the new builds are installed.
- **Old data stays** until the user confirms everything works. The script prints the cleanup command for
  later.
- **The user then checks:**
  - the layout loads
  - resume works
  - the sidebar keeps its width and last page
  - the Bandcamp wishlist and login work
  - Spotify artist search works
  - artist photos show without being downloaded again
  - MilkDrop presets are still there

### 6. Build and release automation
- **Scripts do the work; the workflow only calls them.** Everything runs on the user's Mac too.
  - `Scripts/ci/setup_sdk.sh`: downloads the SDK and checks it against a SHA-256 kept in the repo. Then it
    extracts it and builds its five libraries, universal, into the paths the project generators expect
    (`pfc/build/Release/libpfc-Mac.a` and so on).
  - `Scripts/ci/build_all.sh`: runs each component's `Scripts/build.sh --release --regenerate` (tests gate
    the build, as today). It then packages each as `<file name>.fb2k-component` (zip layout
    `mac/<file name>.component`).
  - `Scripts/ci/release.sh`: works out what is new, writes the notes, tags and publishes. `--dry-run` prints
    the plan without publishing.
- **Workflow `.github/workflows/build-and-release.yml`:**
  - runs on push to `main`, or by hand
  - `runs-on: macos-26`
  - `permissions: contents: write`
  - one run at a time; a run in progress is never cancelled
  - caches: the SDK and its built libraries (key: SDK version, checksum and Xcode version); projectM (key:
    patches, `build_projectm.sh`, CPU architecture, Xcode version and cmake version)
- **When a release happens:**
  - Every push builds and tests all five components.
  - A component is new when tag `<file name>-v<version>` does not exist.
  - If any component is new, one release is published:
    - tag `YYYY.MM.DD`, with `.2`, `.3` for later releases the same day
    - title like "2026-12-09: Library Shell 1.0.0, Player Bar 1.0.0"
    - notes: each new component's CHANGELOG section for its version, else its `[Unreleased]` section, else
      the run fails before anything is published. Then a table of all five current versions.
    - files: all five `.fb2k-component` files and `foobar2000-mac-shell-layout.txt`. A new component's file
      comes from this run's build. Every other component's file is copied from its last release (my call), so
      each file is always the one its version tag stands for. If a component's code changed since its tag
      without a version bump, the run log warns about it, but the run does not fail.
    - marked latest
  - The component tags `<file name>-v<version>` go on the same commit.
- **All or nothing:** nothing is published until every component is built and every note is found. A failed
  run must be safe to re-run: it never leaves component tags without a published release, and never makes a
  duplicate release.
- **Signing:** ad-hoc (`CODE_SIGN_IDENTITY=-`), as local builds are signed today.
- **Architectures:** MilkDrop Visualizer is built for Apple Silicon only (the runner's architecture). The
  other four are built universal.

### 7. Download test
After the first release, I download its files on the user's Mac through a browser, install them from those
downloads, and confirm all five load. If macOS blocks them, the README explains the way past it that the test
shows works. That is either the "Open Anyway" button in Privacy & Security or an `xattr` command. This needs
foobar2000 restarts, so I ask the user first. README changes don't need a new release.

### 8. README and docs
- **README, for strangers:**
  - a screenshot taken from the user's screen, with their permission
  - what each component does
  - requirements: an Apple Silicon Mac, macOS 12 or later, foobar2000 v2 for Mac
  - installing in about four steps: download from the latest release, add the components in foobar2000, set
    up the layout, restart
  - optional setup: Bandcamp login, and Spotify keys for artist search
  - credits and licence
- **`BUILDING.md`:** SDK setup, the build scripts, tests, and running the CI scripts locally.
- **`CONTRIBUTING.md` and `CLAUDE.md`:** to release, bump the version in `shared/version.h`, add its
  CHANGELOG section, and merge to `main`.

### 9. After the switch
The user develops in the new repo from then on. The old fork, and its unpushed `development` commits (which
come along through the filter), stay as they are. The old fork still shows the user's personal email in about
165 pushed commits. Whether to delete it is the user's call (GitHub doesn't let a public fork go private). The
user turns on two GitHub email settings: "Keep my email addresses private" and "Block command line pushes that
expose my email". Claude's notes for this project are copied to the new
repo's project.

## Order
1. Build the new repo locally: filtering, renames, About and licence, versions, migration script. Run the
   migration on the user's Mac, and the user checks their setup. Nothing is published in this step.
2. Write the CI scripts and do a dry run locally. Create the GitHub repo (after the user okays it) and push.
   The first workflow run publishes the 1.0.0 release.
3. Run the download test, then finish the README with the screenshot.

## Left to the builder
- The exact `git filter-repo` invocation and any further docs to carry over.
- How the release script gets all-or-nothing and safe re-runs.
- The cache key details, and the SDK library build commands (confirm their output paths with a local dry run).
- The real foobar2000 for Mac steps for installing a component and applying a layout, checked before the
  README states them.
- The migration script's language. Bash, `sqlite3` and `security` are enough.
- Whether the code builds with Xcode 26 on the runner. If it doesn't, pick the runner's newest Xcode, or
  guard the newer API calls.
