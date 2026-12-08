# foobar2000 Mac Shell

Five foobar2000 v2 for Mac components in one repo.

| Component | Folder | Version macro (`shared/version.h`) |
|-----------|--------|------------------------------------|
| Library Shell | `components/foo_library_shell/` | `LIBRARY_SHELL_VERSION` |
| Player Bar | `components/foo_player_bar/` | `PLAYER_BAR_VERSION` |
| Album Grid | `components/foo_album_grid/` | `ALBUM_GRID_VERSION` |
| MilkDrop Visualizer | `components/foo_vis_milkdrop/` | `MILKDROP_VISUALIZER_VERSION` |
| Bandcamp | `components/foo_bandcamp/` | `BANDCAMP_VERSION` |

Shared code is in `shared/`, CI scripts in `Scripts/ci/`, repo tests in `Scripts/tests/`.

## Build and test (CRITICAL)

**Build only through the component's `Scripts/` folder. Never call `xcodebuild` directly** (the one exception is the SDK library build in `Scripts/ci/setup_sdk.sh`). Direct builds write to DerivedData and the install step then copies a stale binary.

```bash
# From components/<file name>/:
./Scripts/build.sh              # Release build (unit tests run first)
./Scripts/build.sh --clean      # clean rebuild
./Scripts/build.sh --regenerate # after adding or removing source files
./Scripts/build.sh --debug      # Debug configuration
./Scripts/build.sh --install    # also install into foobar2000 (never as an agent)
```

The script prints `BUILD SUCCEEDED` or `BUILD FAILED`.

- `BUILD SUCCEEDED`: safe to proceed.
- `BUILD FAILED`: stop, read the error output (and `build/build.log`), fix it. Never report a build as passed without seeing `BUILD SUCCEEDED`; if the banner is missing, rebuild.

SDK setup and the CI scripts: see `BUILDING.md`. Do not set `FB2K_SDK_PATH` to an absolute path.

## Release rule

Pushing to `main` releases every component whose version is new. To release:

1. Bump the version in `shared/version.h`.
2. Add a `## [x.y.z] - YYYY-MM-DD` section to the component's `CHANGELOG.md` and a matching line to the root `CHANGELOG.md`.
3. Merge to `main`, fast-forward only (rebase onto `main` first).

Never create tags or release packages by hand: `Scripts/ci/release.sh` (run by the workflow) does it.

## Changelog

Two levels: `components/<file name>/CHANGELOG.md` (detailed) and the root `CHANGELOG.md` (summary). When a component changelog gets an entry, add the same entry, without Technical subsections, to the root one.

Keep entries compact: one line per item, bold the area, then a short description.

```
- **Space key**: Now toggles play/pause instead of track selection; starts playback when stopped.
- **Scroll rendering**: Tracks no longer appear blank when scrolling outside the initial viewport.
```

## Commits and content

- Commit with the GitHub noreply address.
- Never add author names, initials or donation links to code, docs, release notes or commit messages.
- Unsigned builds are fine; unsigned commits must not be pushed.

## Knowledge base

- Before changing something, read `docs/` for existing patterns, and `CONTRIBUTING.md` for the workflow.
- After solving a hard problem, write or update `docs/<topic>.md` with the finding: API quirks, SDK gotchas, non-obvious fixes.

## Worktree safety (CRITICAL)

Worktrees hold active, uncommitted work. Never use destructive git commands on them.

| Command | Why dangerous |
|---------|---------------|
| `git checkout --theirs <file>` | Replaces the local file, discarding local changes |
| `git rebase -X theirs` | Auto-resolves every conflict by dropping local changes |
| `git stash drop` | Permanently deletes stashed changes |
| `git reset --hard` | Destroys all uncommitted changes |

### Safe rebase procedure

Zero data loss: if any step fails, roll back and stop.

```bash
git status                                          # 1. uncommitted changes?
git stash push -m "pre-rebase: $(date +%Y%m%d-%H%M%S)"   # 2. only if there are
git fetch origin && git rebase origin/main          # 3. rebase
# 4. If the rebase fails: git rebase --abort, git stash pop, stop and report the conflicting commits.
git stash pop                                       # 5. restore the stash
# 6. If stash pop conflicts, the stash is kept. Run git checkout -- . to clean the tree,
#    stop, and report the conflicting files and the stash ref.
```

Rules: never use `-X theirs` or any auto-resolution; never drop a stash; never continue past a failed step. Skip steps 2, 5 and 6 when the tree is clean. Conflicts need human judgement.
