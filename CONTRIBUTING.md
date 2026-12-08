# Contributing

## Workflow

- Work on a branch, build with `components/<name>/Scripts/build.sh` (see [BUILDING.md](BUILDING.md)), and keep the unit tests passing.
- Put testable logic in `src/Core/`, free of the foobar2000 SDK: [docs/testable-core-pattern.md](docs/testable-core-pattern.md).
- `main` takes fast-forward merges only (rebase onto `main` first; no merge commits).
- Commit with your GitHub noreply address.
- Do not add author names, initials or donation links to code, docs or release notes.

## Releasing

Pushing to `main` publishes a release for every component whose version is new.

1. Bump the version in `shared/version.h`.
2. Add a `## [x.y.z] - YYYY-MM-DD` section to that component's `CHANGELOG.md` and a matching line to the root `CHANGELOG.md`.
3. Merge to `main` (fast-forward only).

The workflow builds all five components, then `Scripts/ci/release.sh` tags `<file name>-v<version>` and attaches the `.fb2k-component` files.

## Changelog style

One line per item: the area in bold, then a short description.

```
- **Space key**: Now toggles play/pause instead of track selection.
```
