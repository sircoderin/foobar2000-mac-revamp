# Standalone repo, renamed components and automatic releases Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Move the five components into a new public repo `sircoderin/foobar2000-mac-shell` under their new names. Move the user's own setup over without loss. Make every push to `main` build and test on GitHub, and publish a release when a version goes up.

**Architecture:**
- **Repo:** filtered from the fork with `git filter-repo`. Paths are renamed afterwards in ordinary commits. Each component lives in `components/<file name>/` with its own `Scripts/build.sh`, which is unchanged in shape.
- **Migration:** a one-off bash script copies the user's settings (sqlite rows), layout, folders and Keychain items from the old names to the new.
- **CI:** three bash scripts under `Scripts/ci/` do all the work and also run on the Mac. A thin GitHub Actions workflow calls them.

**Tech Stack:**
- Objective-C++ against foobar2000 SDK 2025-03-07; Ruby project generators
- bash, `sqlite3`, `security`, `git filter-repo`, `gh`
- GitHub Actions on `macos-26`

**Spec:** `docs/superpowers/specs/2026-12-08-standalone-repo-and-releases-design.md`

## Global Constraints
- Every GUID stays exactly as it is.
- **New names:**

  | Old | File name | Display name | Layout name | Settings prefix | Version macro |
  |---|---|---|---|---|---|
  | ShellVanced | `foo_library_shell` | `Library Shell` | `library_shell` | `foo_library_shell.` | `LIBRARY_SHELL_VERSION` |
  | PlayVanced | `foo_player_bar` | `Player Bar` | `player_bar` | `foo_player_bar.` | `PLAYER_BAR_VERSION` |
  | AlbumViewVanced | `foo_album_grid` | `Album Grid` | `album_grid` | `foo_album_grid.` | `ALBUM_GRID_VERSION` |
  | MilkVanced | `foo_vis_milkdrop` | `MilkDrop Visualizer` | `milkdrop_visualizer` | `foo_vis_milkdrop.` | `MILKDROP_VISUALIZER_VERSION` |
  | Bandcamp | `foo_bandcamp` | `Bandcamp` | (none) | `foo_bandcamp.` | `BANDCAMP_VERSION` |

- **Names derived from those:**
  - bundle ID `com.foobar2000.<file name with _ replaced by ->` (e.g. `com.foobar2000.foo-library-shell`)
  - component folder `components/<file name>/`
  - `sdk_config.rb` version key = file name
  - component tag `<file name>-v<version>`
- `match_name` accepts exactly the display name and the layout name. No old aliases.
- All five versions are `1.0.0`. The `*_VERSION_INT` macros are deleted (nothing reads them).
- No author name anywhere: no Ko-fi or support link, no "JL".
  - Credit line: `Builds on Jenda Legenda's fb2k-components-mac-suite (MIT).`
  - Source URL: `https://github.com/sircoderin/foobar2000-mac-shell`
  - Copyright line: `Copyright (c) 2026 foobar2000-mac-shell contributors`
- No commit in the new repo may contain `OLD_PERSONAL_EMAIL`. The user's commits use `sircoderin <23417799+sircoderin@users.noreply.github.com>`. Jenda's commits are untouched.
- **Builds:**
  - only through `components/<name>/Scripts/build.sh`, never `xcodebuild` directly (the SDK library build in `Scripts/ci/setup_sdk.sh` is the one exception)
  - a build has passed only when `BUILD SUCCEEDED` is printed
  - subagents never pass `--install` and never touch `~/Library/foobar2000-v2`
- **Commits:**
  - run as `timeout 10 git commit …`; on failure or timeout, retry with `--no-gpg-sign` and report the sha as unsigned
  - nothing is pushed until Task 10
- **Done check:** a case-insensitive search for `vanced|foo_jl` over tracked files finds only:
  - `Scripts/migrate_from_fork.sh` and its test
  - CHANGELOG "renamed from" lines and "Before the rename" headings
  - `foo_jl_queue_manager` in Player Bar
  - the credit lines
  - the spec and plan under `docs/superpowers/`
  Internal `jl_` identifiers in `shared/jl_remote_albums_api.h` and `ShortcutHints.h` stay, per the spec.

## Review Focus
1. **The user's settings survive a second migration run.** Re-running the migration after foobar2000 has
   written new values must not overwrite them (Task 6: `rerun_keeps_newer_values`).
2. **Old data is never deleted or changed.** Rollback means reinstalling the old components, so every old
   key, folder and Keychain item must still be there afterwards (Task 6: `old_data_untouched`).
3. **A re-run of a failed release never makes a duplicate release or orphaned tags** (Task 8:
   `resume_after_tag_push_failure`, `stale_draft_is_replaced`).
4. **Unbumped components ship the exact file from their last release**, not a rebuild (Task 8:
   `unbumped_component_reuses_published_asset`).
5. **The layout file still loads after migration** when element names carry indentation or trailing
   parameters (Task 6: `layout_names_rewritten_keep_indent_and_params`).

---

### Task 1: Create the new repo locally (controller)

**Files:**
- Create: `~/Documents/Workspace/foobar2000-mac-shell/` (filtered clone)
- Commit in the fork first: the spec and this plan (`docs/superpowers/…`), so the filter carries them

**Interfaces:**
- Produces: repo at `~/Documents/Workspace/foobar2000-mac-shell` with branch `main`. It holds the old paths (`extensions/foo_jl_*_mac`), rewritten identities and no tags. `SDK-2025-03-07/` is symlinked from the fork (gitignored).

- [ ] **Step 1: Commit the spec and plan in the fork's `development` (local only)**
Run: `git add docs/superpowers/specs/2026-12-08-standalone-repo-and-releases-design.md docs/superpowers/plans/2026-12-08-standalone-repo-and-releases.md && timeout 10 git commit -m "docs: standalone repo, renames and releases design and plan"`

- [ ] **Step 2: Clone fresh and filter**
```bash
cd ~/Documents/Workspace && git clone --no-local --branch development fb2k-components-mac-suite foobar2000-mac-shell
cd foobar2000-mac-shell && git remote remove origin
git filter-repo --force --paths-from-file <scratch>/keep.txt --mailmap <scratch>/mailmap.txt
git tag -l | xargs -r git tag -d ; git branch -M development main
```
- `keep.txt` lists the five `extensions/foo_jl_<x>_mac/` folders and the 16 shared files from spec section 1.
- `keep.txt` also lists `LICENSE`, `.gitignore`, `docs/shellvanced.md`, `docs/playvanced-resume.md`,
  `docs/testable-core-pattern.md` and `docs/hosting-ui-elements.md`.
- It also lists these specs and plans under `docs/superpowers/`: `2026-11-27-playlist-page*`,
  `2026-11-27-streaming-style-shell*`, `2026-11-28-now-playing-view*`, `2026-12-01-milkdrop-visualizer-design.md`,
  `2026-12-01-milkvanced.md`, `2026-12-03-bandcamp*`, `2026-12-04-bandcamp-wishlist-design.md`,
  `2026-12-08-playvanced-resume*` and `2026-12-08-standalone-repo-and-releases*`. Use `glob:` lines where a
  name ends in `*`.
- `mailmap.txt` has two lines, mapping `sircoderin <OLD_PERSONAL_EMAIL>` and
  `OLD_NAME <OLD_PERSONAL_EMAIL>` to `sircoderin <23417799+sircoderin@users.noreply.github.com>`.

- [ ] **Step 3: Verify the filter**
Run: `git log --format='%an <%ae>|%cn <%ce>' | sort | uniq -c` → only the noreply identity and `Jenda Třešňák <jan.tresnak@knihobot.cz>`.
Run: `git log --all --format=%B%n%an%ae%cn%ce | grep -c OLD_PERSONAL_EMAIL` → `0`.
Run: `git tag -l` → empty.

- [ ] **Step 4: Local config and SDK**
Run: `git config user.email 23417799+sircoderin@users.noreply.github.com && git config user.name sircoderin && ln -s ../fb2k-components-mac-suite/SDK-2025-03-07 SDK-2025-03-07`

- [ ] **Step 5: Prove the file set builds**
Run `./Scripts/build.sh --release` in each of the five `extensions/…` folders. Each must print `BUILD SUCCEEDED`. Nothing to commit.

---

### Task 2: New layout, shared identity and versions

**Files:**
- Move: `extensions/foo_jl_<x>_mac/` → `components/<file name>/` (all five, `git mv`)
- Modify: `shared/version.h`, `shared/sdk_config.rb`, `shared/common_about.h`, `shared/scripts/run_tests.sh`, `.gitignore`, `LICENSE`
- Modify (only the lines the shared renames break): each `components/*/src/Integration/Main.mm` (macro names) and each `components/*/Scripts/generate_xcode_project.rb:16-17` (version key)
- Test: `shared/Tests/sdk_config_test.rb`

**Interfaces:**
- Produces:
  - `Fb2kVersions.get("<file name>")`
  - `Fb2kVersions.build_number_for(version_string) -> Integer`, which is `major*10000 + minor*100 + patch`
  - `Fb2kVersions.get_build_number("<file name>")`
  - `COMPONENT_ABOUT(name, version, description)` in `shared/common_about.h`
  - the version macros from Global Constraints

- [ ] **Step 1: Write the failing Ruby test `shared/Tests/sdk_config_test.rb`**
It uses plain `raise` with no gems. It asserts:
- `build_number_for("1.0.0") == 10000`
- `build_number_for("0.1.0") == 100`
- `build_number_for("1.2.3") == 10203`
- `build_number_for("2.0.0") > build_number_for("1.99.99")`
- `Fb2kVersions.get("foo_library_shell") == "1.0.0"` for all five file names
Make `shared/scripts/run_tests.sh` run it with `ruby` after the C++ tests, so it fails the gate on error.

- [ ] **Step 2: Run it and confirm it fails**
Run: `shared/scripts/run_tests.sh` → FAIL (`build_number_for` undefined).

- [ ] **Step 3: Implement**
- `git mv` the five folders.
- **`version.h`:** keep only the five components' blocks, renamed, each with `"1.0.0"`, and delete `*_VERSION_INT`.
- **`sdk_config.rb`:** `VERSION_MAP` has only the five file-name keys; `build_number_for` as specified;
  `get_build_number` uses it.
- **`common_about.h`:** `COMPONENT_ABOUT` expands to `DECLARE_COMPONENT_VERSION(name, version, description
  "\n\nSource: <URL>\n<credit line>\n<copyright line>")`. Remove the `JL_*` macros.
- **Each `Main.mm`:** switch to `COMPONENT_ABOUT` and the new version macro.
- **Each generator:** call `Fb2kVersions.get("<file name>")`.
- **`.gitignore`:** `extensions/foo_jl_milkvanced_mac/third_party/` becomes
  `components/foo_vis_milkdrop/third_party/`; the `JLConstraintDebugger` line is dropped. Add `dist/` and
  keep `BACKLOG.md` ignored.
- **`LICENSE`:** add the copyright line under Jenda's.

- [ ] **Step 4: Run tests and builds**
Run: `shared/scripts/run_tests.sh` → PASS. Run `./Scripts/build.sh --release --regenerate` in all five `components/*` folders → `BUILD SUCCEEDED` each. (`PROJECT_NAME` is still the old one here; Tasks 3–5 change it.)

- [ ] **Step 5: Commit**
`timeout 10 git commit -am "refactor: components/ layout, shared versions at 1.0.0, neutral About macro"` (after `git add -A components shared`)

---

### Tasks 3–5: Rename each component (parallel lanes; disjoint folders)

All three tasks apply the same checklist inside their own `components/<name>/` folder only:

1. **`Scripts/generate_xcode_project.rb`:** `PROJECT_NAME`, `BUNDLE_ID` and the header comment. Also set
   `CODE_SIGN_IDENTITY = "-";` next to `CODE_SIGN_STYLE` in both configurations. That makes signing ad-hoc
   explicitly, matching today's builds.
2. **`Scripts/build.sh`, `install.sh`, `clean.sh`:** set `PROJECT_NAME`.
3. **`Resources/Info.plist`:** `CFBundleIdentifier`, `CFBundleName` (display name) and
   `NSHumanReadableCopyright` = `<copyright line>. MIT License.`
4. **`src/Integration/Main.mm`:** `VALIDATE_COMPONENT_FILENAME("<file name>.component")`, the About name
   (display name), a description without old names, `match_name` and `get_name` (display name).
5. **Preferences page name** = display name.
6. **Settings prefix, Keychain service, Application Support and Caches folder names** as in Global
   Constraints.
7. **Console prefix** `[<display name>]`, except Bandcamp, which keeps `Bandcamp: `. **Dispatch queue labels**
   use the file name.
8. **Files and classes** that spell an old name are renamed with `git mv`. Every `#import` and use is updated.
9. **Comments in `Tests/`** that name the old folder are updated.
10. **Component docs:**
    - `README.md`: new names.
    - `CHANGELOG.md`: a new top section, `## [1.0.0] - Unreleased`, with one line on what the component does
      and `**Renamed** from <old name>.` Every older entry moves below a `## Before the rename (as <old name>)`
      heading, with its version headings demoted to `###`.
11. **Done check:** a search in the folder for `vanced|foo_jl` (case-insensitive) finds only what Global
    Constraints allows.
12. **Verify:** `./Scripts/clean.sh` if present, then `./Scripts/build.sh --release --regenerate` →
    `BUILD SUCCEEDED`, and `ls build/Release` shows `<file name>.component`.
13. **Commit:** `refactor(<file name>): rename from <old name>`.

### Task 3: Library Shell (`components/foo_library_shell`)

**Interfaces:**
- Consumes: Task 4's class name `AlbumGridController`, unchanged selectors `setWishlistSource:`, `setRemoteSource:` and `setArtistFilter:`, and the GUIDs in `src/…/ElementHost.h`.
- Produces: Keychain service `foo_library_shell.spotify`, accounts `client_id` and `client_secret`. Folders `~/Library/Application Support/foo_library_shell/` and `~/Library/Caches/foo_library_shell/`.

Beyond the checklist:
- `ShellVancedController` becomes `LibraryShellController`. `SVRemoteAlbums.mm:33` uses `NSClassFromString(@"AlbumGridController")`.
- The placeholders read `Install Album Grid to use this section` and `Install MilkDrop Visualizer to use this section`.
- Remove the unused SimPlaylist page host: its `ElementHost.h` GUID constant, `playlistHostView` and the "Install SimPlaylist" placeholder at `ShellVancedController.mm:~625`. First confirm with a search that nothing calls them.
- In `ElementHost.h`, the constants `kSVGuidAlbumViewVanced` and `kSVGuidMilkVanced` become `kSVGuidAlbumGrid` and `kSVGuidMilkDrop`, with values unchanged.
- `docs/shellvanced.md` moves to `docs/library-shell.md`, rewritten with the new names. Its recommended layout uses `library_shell` and `player_bar`, and it no longer mentions Queue Manager, LibVanced or Playlist Organizer.

### Task 4: Player Bar and Album Grid (`components/foo_player_bar`, `components/foo_album_grid`)

**Interfaces:**
- Produces: class `AlbumGridController` (from `AlbumViewVancedController`) with the same selectors.
- Produces: settings keys `foo_player_bar.resume_state`, `foo_player_bar.spectrum_opacity`, `foo_player_bar.show_spectrum_v2` and `foo_album_grid.wishlist_by_date`.
- Produces: drag types `com.foobar2000.player-bar.upnext.rows` and `com.foobar2000.album-grid.albums`.

Beyond the checklist:
- `PlayVanced*` files and classes become `PlayerBar*`; `AlbumViewVanced*` becomes `AlbumGrid*`.
- `PVResume.mm` keeps reading `foo_jl_queue_manager.saved_*` and checking Queue Manager's GUID. Its log line uses `[Player Bar]`.
- The window-title self-match `"Now Playing (AlbumViewVanced)"` becomes `"Now Playing (Album Grid)"`.
- `docs/playvanced-resume.md` moves to `docs/player-bar-resume.md` with the new names.

### Task 5: MilkDrop Visualizer and Bandcamp (`components/foo_vis_milkdrop`, `components/foo_bandcamp`)

**Interfaces:**
- Produces: profile paths `~/Library/foobar2000-v2/milkdrop-presets/` and `milkdrop-shown.bin`, and window autosave name `MilkDropVisualizerWindow`.
- Produces: Keychain service `foo_bandcamp` (accounts `username` and `password`), folders `~/Library/Application Support/foo_bandcamp/` and `~/Library/Caches/foo_bandcamp/covers`, and Subsonic `c=foo_bandcamp` with `User-Agent: foo_bandcamp`.

Beyond the checklist:
- MilkDrop's `ARCHS = "$(NATIVE_ARCH_ACTUAL)"` stays (Apple Silicon only, per the spec).
- `Scripts/build_projectm.sh` writes its stamp as `.milkdrop-patches` instead of `.milkvanced-patches`.
- `README.md` says the visualizer needs an Apple Silicon Mac.

---

### Task 6: Migration script (TDD)

**Files:**
- Create: `Scripts/migrate_from_fork.sh`
- Test: `Scripts/tests/migrate_from_fork_test.sh`

**Interfaces:**
- Consumes: the names from Tasks 3–5 (Global Constraints table).
- Produces: `Scripts/migrate_from_fork.sh [--skip-keychain] [--skip-install]`, which exits 0 on success.
  - Environment overrides (defaults in brackets): `FB2K_PROFILE` [`~/Library/foobar2000-v2`],
    `APP_SUPPORT` [`~/Library/Application Support`], `CACHES` [`~/Library/Caches`], `FOOBAR_PROCESS`
    [`foobar2000`].
  - `--skip-install` still moves the old components aside but installs nothing.

**Behaviour, in order:**
1. **Preflight; any failure exits non-zero before anything changes:**
   - `pgrep -x "$FOOBAR_PROCESS"` finds nothing
   - `sqlite3` exists
   - unless `--skip-install`, every `components/<n>/build/Release/<n>.component` exists
2. **Backups:** `config.sqlite` and `UI-Layout.txt` are copied to `<name>.pre-rename-<YYYYmmdd-HHMMSS>`.
3. **Settings:** for each prefix pair and each table (`config`, `configStrings`, `configInts`, `configReals`,
   `configBlobs`), run `INSERT OR IGNORE INTO t(name,value) SELECT '<new>.'||substr(name,<len+1>), value FROM t
   WHERE substr(name,1,<len>)='<old>.'`. Then, in `configStrings` rows with a new prefix, `replace()` these
   absolute paths:
   - `$FB2K_PROFILE/milkvanced-presets` → `$FB2K_PROFILE/milkdrop-presets`
   - `$APP_SUPPORT/foo_jl_<x>` → `$APP_SUPPORT/<new>`
   - `$CACHES/foo_jl_<x>` → `$CACHES/<new>`
4. **Layout:** in `UI-Layout.txt`, a line whose first word (after indentation) is an old element name has
   that word replaced, keeping indentation and the rest of the line. The old names:
   - `ShellVanced|shellvanced|vanced_shell` → `library_shell`
   - `PlayVanced|playvanced|play_vanced|NowPlaying|nowplaying|now_playing|foo_jl_playvanced|jl_playvanced`
     → `player_bar`
   - `AlbumViewVanced|albumviewvanced|album_view_vanced` → `album_grid`
   - `MilkVanced|milkvanced|milk_vanced` → `milkdrop_visualizer`
5. **Folders:** `ditto` each existing old folder to its new path only if the new path is absent:
   - `$APP_SUPPORT/foo_jl_<x>` and `$CACHES/foo_jl_<x>`
   - `$FB2K_PROFILE/milkvanced-presets`
   - `milkvanced-shown.bin`
6. **Keychain** (skipped with `--skip-keychain`): for (`foo_jl_shellvanced.spotify` → `foo_library_shell.spotify`,
   accounts `client_id` and `client_secret`) and (`foo_jl_bandcamp` → `foo_bandcamp`, accounts `username` and
   `password`):
   - skip if the new item exists; else read with `security find-generic-password -s OLD -a ACCT -w` into a
     variable, never echoed
   - write with `security add-generic-password -s NEW -a ACCT -w "$val" -T /Applications/foobar2000.app
     -T /usr/bin/security`
   - list any failure under "re-enter in Preferences"
7. **Components:** `user-components/foo_jl_<x>` → `user-components-disabled/fork-<timestamp>/` (`mv`). Unless
   `--skip-install`, run `components/<n>/Scripts/install.sh` for each.
8. **Summary:** print what was copied or skipped, the backup paths, and the cleanup command for the old data.

- [ ] **Step 1: Write the failing test `Scripts/tests/migrate_from_fork_test.sh`**
It builds a fixture under `mktemp -d`:
- a `config.sqlite` with the five-table schema `(name TEXT UNIQUE PRIMARY KEY NOT NULL, value …)`, holding:
  - `foo_jl_shellvanced.sidebar_width=240` in `configInts`
  - `foo_jl_playvanced.resume_state` in `configStrings`
  - `foo_jl_milkvanced.last_preset="$FB2K_PROFILE/milkvanced-presets/a.milk"`
  - `foo_jl_bandcamp.wishlist_profile="x"`
  - an already present `foo_player_bar.spectrum_opacity=7` next to an old `foo_jl_playvanced.spectrum_opacity=3`
  - an unrelated `foo_jl_queue_manager.saved_paths`
- a `UI-Layout.txt` with `  ShellVanced`, ` playvanced` and `  milkvanced opacity=50`
- old Application Support and Caches folders, each with a file
- `milkvanced-presets/a.milk`, `milkvanced-shown.bin`, and the five old component folders

It runs the script with the overrides plus `--skip-keychain --skip-install` and checks these, each as a
named function that prints PASS or FAIL:
- `settings_copied`: `foo_library_shell.sidebar_width=240`; `foo_player_bar.resume_state` equals the old
  value; `foo_bandcamp.wishlist_profile=x`
- `existing_new_key_kept`: `foo_player_bar.spectrum_opacity=7`
- `preset_path_rewritten`: `foo_vis_milkdrop.last_preset` ends in `/milkdrop-presets/a.milk`
- `queue_manager_untouched`: no `foo_player_bar.saved_paths`, and the queue manager row is unchanged
- `layout_names_rewritten_keep_indent_and_params`: lines read `  library_shell`, ` player_bar` and
  `  milkdrop_visualizer opacity=50`
- `folders_copied`: new folders and files exist with the same content
- `old_data_untouched`: every old row, folder and file is still present and byte-identical
- `backups_made`: both `*.pre-rename-*` files exist
- `old_components_moved`: `user-components/foo_jl_*` is gone, and `user-components-disabled/fork-*/` holds
  all five
- `rerun_keeps_newer_values`: after setting `foo_library_shell.sidebar_width=300` and re-running, it stays
  300 and the run exits 0
- `refuses_while_running`: with `FOOBAR_PROCESS=launchd`, the script exits non-zero and the db dump is
  unchanged

- [ ] **Step 2: Run it and confirm it fails**
Run: `bash Scripts/tests/migrate_from_fork_test.sh` → FAIL (script missing).

- [ ] **Step 3: Implement `Scripts/migrate_from_fork.sh`**
Implement the behaviour list above, with `set -euo pipefail`. Each step is a function, called from a `main`
that runs preflight first.

- [ ] **Step 4: Run it and confirm it passes**
Run: `bash Scripts/tests/migrate_from_fork_test.sh` → all PASS, exit 0.

- [ ] **Step 5: Commit**
`feat: one-off migration from the fork's component names`

---

### Task 7: Move the user's setup over (controller, with the user)

- [ ] **Step 1:** Run all five `components/*/Scripts/build.sh --release` → `BUILD SUCCEEDED` each.
- [ ] **Step 2:** Ask the user before quitting foobar2000. Then run `Scripts/migrate_from_fork.sh` with no flags. The user approves each Keychain prompt.
- [ ] **Step 3:** Start foobar2000. The user checks:
  - the layout loads (Library Shell on top, Player Bar below)
  - resume restores the track and queue
  - the sidebar keeps its width and last page
  - the Bandcamp wishlist and login work
  - Spotify artist search works
  - artist photos show without being downloaded again
  - MilkDrop presets are present
  - each About page shows the new name, the source URL and the credit line, and no author
- [ ] **Step 4:** Anything wrong is fixed in the owning task's folder and re-run. The old data stays until the user says so.

---

### Task 8: CI scripts (TDD for the release logic)

**Files:**
- Create: `Scripts/ci/components.sh`, `Scripts/ci/setup_sdk.sh`, `Scripts/ci/sdk.sha256`, `Scripts/ci/build_all.sh`, `Scripts/ci/release_lib.sh`, `Scripts/ci/release.sh`, `layouts/foobar2000-mac-shell-layout.txt`
- Test: `Scripts/tests/release_lib_test.sh`

**Interfaces:**
- Consumes: `shared/version.h` macros and `components/<n>/Scripts/build.sh`.
- Produces:
  - `components.sh` (sourced): `COMPONENTS=(foo_library_shell foo_player_bar foo_album_grid foo_vis_milkdrop foo_bandcamp)`,
    `display_name <n>`, `version_macro <n>` and `component_version <n>` (reads `version.h`).
  - `setup_sdk.sh [--dest DIR]` (default: repo root). It skips everything if all five libraries already
    exist. Otherwise it downloads `https://www.foobar2000.org/downloads/SDK-2025-03-07.7z` into a fresh
    `mktemp -d`, checks `shasum -a 256 -c` against `sdk.sha256`, and extracts with `7z x` (falling back to
    `7zz`) into `DIR/SDK-2025-03-07/`. It then builds `pfc/pfc.xcodeproj`, `foobar2000/SDK/foobar2000_SDK.xcodeproj`,
    `foobar2000/shared/shared.xcodeproj`, `foobar2000/helpers/foobar2000_SDK_helpers.xcodeproj` and
    `foobar2000/foobar2000_component_client/foobar2000_component_client.xcodeproj` with `-configuration Release
    ARCHS="arm64 x86_64" ONLY_ACTIVE_ARCH=NO SYMROOT=<project dir>/build`. It fails unless each `.a` named in
    the generators exists and `lipo -info` lists both architectures.
  - `build_all.sh`: for each component, `Scripts/build.sh --release --regenerate`. It then writes
    `dist/<n>.fb2k-component`, whose zip entries all start with `mac/<n>.component/`.
  - `release_lib.sh` (sourced, pure, no network):
    - `changelog_section FILE VERSION` prints the body under `## [VERSION]`, else under `## [Unreleased]`,
      stopping at the next `## `. It returns 1 if both are empty.
    - `next_release_tag DATE_DOTTED EXISTING_TAG...` prints `DATE`, `DATE.2`, `DATE.3`…
    - `release_title DATE_DASHED "Name ver"...` prints `2026-12-09: Library Shell 1.0.0, Player Bar 1.0.0`.
  - `release.sh [--dry-run]`: needs all tags fetched and `GH_TOKEN` unless `--dry-run`.

**`release.sh` algorithm:**
1. A component is **new** if `refs/tags/<n>-v<version>` is absent.
2. If none are new, print `nothing to release` and exit 0.
3. Build the notes:
   - for each new component, `## <Display> <version>` and its `changelog_section` (a missing section fails
     here, before any network call)
   - a table of all five display names and versions
4. Gather the assets into `mktemp -d`:
   - new components: `dist/<n>.fb2k-component`
   - other components: find the date tag on the commit of `<n>-v<version>` and run
     `gh release download <that tag> -p <n>.fb2k-component`. If none is found, fail.
   - `layouts/foobar2000-mac-shell-layout.txt`
5. Publish:
   - If a published release's date tag already points at `HEAD`, skip to step 6.
   - Otherwise, delete any draft release targeting `HEAD`. Then run
     `gh release create <next_release_tag> --draft --target HEAD --title … --notes-file … <assets>`, followed by
     `gh release edit <tag> --draft=false --latest`.
6. Create lightweight tags `<n>-v<version>` at `HEAD` for the new components, then `git push --atomic origin
   <those tags>`.
7. With `--dry-run`, print the tag, title, notes and asset list, and stop before any `gh` or `git push`.

- [ ] **Step 1: Write the failing test `Scripts/tests/release_lib_test.sh`**
It uses fixture CHANGELOGs in `mktemp -d` and a throwaway git repo with stub `gh` and `git push` (a `PATH`
shim that logs calls). Each check is a named function:
- `section_for_version`: picks the right section, stops at the next `## `
- `falls_back_to_unreleased`
- `missing_section_fails`
- `next_tag_same_day`: with `2026.12.09` and `2026.12.09.2` existing, gives `2026.12.09.3`
- `title_format`
- `nothing_new_exits_quietly`
- `unbumped_component_reuses_published_asset`: the stub logs `release download 2026.12.09 -p foo_player_bar.fb2k-component`
- `resume_after_tag_push_failure`: a published date tag at `HEAD` and missing component tags → no `release create`, then tags pushed
- `stale_draft_is_replaced`: a draft at `HEAD` → `release delete` before `release create`
- `dry_run_publishes_nothing`: the stub log has no `release create`, `release edit` or `push`

- [ ] **Step 2: Run it and confirm it fails**
Run: `bash Scripts/tests/release_lib_test.sh` → FAIL.

- [ ] **Step 3: Implement the scripts and write the layout file**
The layout file is two thin splitters, with `library_shell` above `player_bar`, the same shape as the user's
`UI-Layout.txt`. Write `sdk.sha256` from a fresh download.

- [ ] **Step 4: Run the tests, then do the local dry runs**
- Run: `bash Scripts/tests/release_lib_test.sh` → all PASS.
- Run: `Scripts/ci/setup_sdk.sh --dest "$(mktemp -d)"` → five fat libraries reported.
- Run: `Scripts/ci/build_all.sh` → five files in `dist/`, and `unzip -l` shows the `mac/` layout.
- Run: `Scripts/ci/release.sh --dry-run` → all five listed as new; tag is today's date.

- [ ] **Step 5: Commit**
`ci: SDK setup, build-all and release scripts with tests`

---

### Task 9: Workflow, root docs and repo checks

**Files:**
- Create: `.github/workflows/build-and-release.yml`, `README.md`, `BUILDING.md`, `CONTRIBUTING.md`, `CLAUDE.md`, `CHANGELOG.md`

**Interfaces:**
- Consumes: the Task 8 scripts.

- [ ] **Step 1: Workflow**
- Triggers: `push` to `main`, and `workflow_dispatch`.
- `permissions: contents: write`.
- `concurrency: {group: release, cancel-in-progress: false}`.
- One job, `runs-on: macos-26`, with these steps:
  - checkout (current major), `fetch-depth: 0`
  - print `xcodebuild -version` and `cmake --version` into step outputs
  - `actions/cache` (current major) for `SDK-2025-03-07`. Key: `sdk-2025-03-07-${{ hashFiles('Scripts/ci/sdk.sha256','Scripts/ci/setup_sdk.sh') }}-<xcode>`.
  - `actions/cache` for `components/foo_vis_milkdrop/third_party`. Key: `projectm-${{ hashFiles('components/foo_vis_milkdrop/patches/*.patch','components/foo_vis_milkdrop/Scripts/build_projectm.sh') }}-${{ runner.arch }}-<xcode>-<cmake>`.
  - `Scripts/tests/release_lib_test.sh`
  - `Scripts/tests/migrate_from_fork_test.sh`
  - `Scripts/ci/setup_sdk.sh`
  - `Scripts/ci/build_all.sh`
  - upload `dist/` as an artifact (`if: always()`)
  - `Scripts/ci/release.sh` with `GH_TOKEN: ${{ github.token }}`

- [ ] **Step 2: Root docs**
- **README** (for strangers; no author named):
  - a screenshot placeholder, filled in at Task 11
  - one line per component
  - requirements: Apple Silicon Mac, macOS 12+, foobar2000 v2 for Mac
  - install steps, checked against foobar2000 for Mac before writing: how to add a `.fb2k-component`, and
    how to apply the layout
  - optional Bandcamp and Spotify setup
  - Credits (Jenda's suite) and Licence
- **BUILDING.md:** SDK setup via `Scripts/ci/setup_sdk.sh`, per-component builds, tests, and running the CI
  scripts locally.
- **CONTRIBUTING.md:** to release, bump the version in `shared/version.h`, add the
  `## [x.y.z] - YYYY-MM-DD` CHANGELOG section, and merge to `main` (fast-forward only).
- **CLAUDE.md:** adapted from the fork's: component folders, build rules and the banner check, the release
  rule, the worktree-safety rules, no author or initials, noreply email. Drop the `dev/<name>` branch
  mapping and the `release_component.sh` instructions.
- **CHANGELOG.md:** `## [Unreleased]` with one line per component, `**<Display>** 1.0.0: first release
  under this name (was <old>).`
- **Component CHANGELOGs:** `- [1.0.0] - Unreleased` becomes `## [1.0.0] - <push date>`. This is done in
  Task 10, step 1.

- [ ] **Step 3: Repo checks**
- The done check from Global Constraints passes.
- `git log --all --format='%ae %ce' | grep -c gmail` → `0`.
- Every test script passes, `Scripts/ci/build_all.sh` succeeds, and `release.sh --dry-run` matches Task 8.

- [ ] **Step 4: Commit**
`docs: README, building and contributing guides; ci: build-and-release workflow`

---

### Task 10: Publish (controller, with the user)

- [ ] **Step 1:** Date the five component CHANGELOG `1.0.0` sections with today's date, then commit.
- [ ] **Step 2:** Ask the user before creating the repo. Then run `gh repo create sircoderin/foobar2000-mac-shell --public --description "<one line>" --source . --remote origin`.
- [ ] **Step 3:** Run `git log origin/main..main --format='%ae %ce' | grep -c gmail` → `0`. Then `git push -u origin main`.
- [ ] **Step 4:** Watch the run with `gh run watch`. If the build fails on Xcode 26, fix it (pick the runner's newest Xcode in the workflow, or guard newer APIs), commit and push. Expect one release `<date>` with seven files: five components, the layout file, and the notes in the body. Expect five `<n>-v1.0.0` tags.
- [ ] **Step 5:** Copy the memory files to the new project's memory folder.

### Task 11: Download test and screenshot (controller, with the user)

- [ ] **Step 1:** Ask first. Download the release files in a browser. Quit foobar2000, move the installed five aside, install from the downloads, start foobar2000, and confirm all five load (console and About). Put the user's install back afterwards.
- [ ] **Step 2:** If macOS blocked anything, add the fix that worked to the README.
- [ ] **Step 3:** Ask first, then take the README screenshot of the user's foobar2000 window. Commit and push (no version bump, so no release).
