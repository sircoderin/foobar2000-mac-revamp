# Building

Needs a Mac with Xcode (and its command line tools), Ruby, and `cmake` (for the MilkDrop Visualizer's projectM build). `7z` is optional: `Scripts/ci/setup_sdk.sh` extracts the SDK with macOS's own `tar` first and falls back to `7z` or `7zz`.

## 1. SDK

```bash
Scripts/ci/setup_sdk.sh
```

Downloads the foobar2000 SDK, checks it against `Scripts/ci/sdk.sha256`, and builds its libraries into `SDK-2025-03-07/` at the repo root. It skips the work when the libraries already exist. The component build scripts find the SDK there. Do not set `FB2K_SDK_PATH` to an absolute path: the project generators do not cope with it.

## 2. One component

From the repo root:

```bash
cd components/foo_library_shell     # or foo_player_bar, foo_album_grid, foo_vis_milkdrop, foo_bandcamp
./Scripts/build.sh                  # Release build, runs the unit tests first
./Scripts/build.sh --clean          # clean rebuild
./Scripts/build.sh --regenerate     # after adding or removing source files
./Scripts/build.sh --debug          # Debug configuration
./Scripts/build.sh --install        # also copy into foobar2000 (changes your foobar2000 setup)
```

A build counts only when `BUILD SUCCEEDED` is printed. Always build through `Scripts/build.sh`; calling `xcodebuild` directly writes to DerivedData and the install step then copies a stale binary. The one exception is `Scripts/ci/setup_sdk.sh`.

## 3. Tests

Each component's build runs its tests first (`components/<name>/Scripts/run_tests.sh`) and stops if one fails. Run them alone with that script. Repo-level tests (`jq` is needed only for `release_lib_test.sh`):

```bash
/bin/bash Scripts/tests/release_lib_test.sh
/bin/bash Scripts/tests/migrate_from_fork_test.sh
```

## 4. The CI scripts locally

```bash
Scripts/ci/build_all.sh              # builds, tests and packages all five into dist/*.fb2k-component
Scripts/ci/release.sh --dry-run      # prints which releases would be published; changes nothing
```

`build_all.sh` never installs anything. `release.sh` without `--dry-run` publishes GitHub releases and needs `gh` and `GH_TOKEN`; the workflow in `.github/workflows/build-and-release.yml` runs it on pushes to `main`.
