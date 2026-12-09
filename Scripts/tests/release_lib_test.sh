#!/bin/bash
# Tests for Scripts/ci/release_lib.sh and Scripts/ci/release.sh.
# Runs only against mktemp fixtures: throwaway git repos, with PATH shims for
# `gh` (logs argv, answers queries from a JSON fixture) and `git push` (logged,
# never sent). Every other git subcommand goes to the real git.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
CI="$HERE/../ci"

T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT

command -v jq >/dev/null 2>&1 || { echo "FAIL jq is required by the gh shim"; exit 1; }
REAL_GIT="$(command -v git)"

NAMES="foo_library_shell foo_player_bar foo_album_grid foo_vis_milkdrop foo_bandcamp"

# --- shims -------------------------------------------------------------------
mkdir -p "$T/bin"
cat > "$T/bin/git" <<EOF
#!/bin/bash
if [ "\${1:-}" = push ]; then
  echo "git \$*" >> "\$STUB_LOG"
  exit 0
fi
exec "$REAL_GIT" "\$@"
EOF
cat > "$T/bin/gh" <<'EOF'
#!/bin/bash
# gh stub: logs argv; `release list|view|download` answer from $GH_RELEASES,
# a JSON array of {tagName,isDraft,targetCommitish}.
# GH_FAIL=<subcommand> makes `gh release <subcommand>` fail like a network error.
echo "gh $*" >> "$STUB_LOG"
[ "${1:-}" = release ] || exit 0
sub="${2:-}"; shift 2
if [ -n "${GH_FAIL:-}" ] && [ "$sub" = "$GH_FAIL" ]; then echo "HTTP 502: Bad Gateway" >&2; exit 1; fi
jqexpr="."; tag=""; pattern=""; dir="."
while [ $# -gt 0 ]; do
  case "$1" in
    --jq|-q) jqexpr="$2"; shift 2 ;;
    --json|--limit|-L) shift 2 ;;
    -p|--pattern) pattern="$2"; shift 2 ;;
    -D|--dir) dir="$2"; shift 2 ;;
    -*) shift ;;
    *) [ -z "$tag" ] && tag="$1"; shift ;;
  esac
done
case "$sub" in
  list)
    jq -r "$jqexpr" "$GH_RELEASES" ;;
  view)
    obj="$(jq -c --arg t "$tag" '.[] | select(.tagName == $t)' "$GH_RELEASES" | head -1)"
    [ -n "$obj" ] || { echo "release not found" >&2; exit 1; }
    printf '%s\n' "$obj" | jq -r "$jqexpr" ;;
  download)
    published="$(jq -r --arg t "$tag" '.[] | select(.tagName == $t and .isDraft == false) | .tagName' "$GH_RELEASES")"
    [ -n "$published" ] || { echo "release not found" >&2; exit 1; }
    mkdir -p "$dir" && echo "downloaded $tag" > "$dir/$pattern" ;;
esac
exit 0
EOF
chmod +x "$T/bin/git" "$T/bin/gh"

# --- fixtures ----------------------------------------------------------------
display_of() {
  case "$1" in
    foo_library_shell) echo "Library Shell" ;;
    foo_player_bar) echo "Player Bar" ;;
    foo_album_grid) echo "Album Grid" ;;
    foo_vis_milkdrop) echo "MilkDrop Visualizer" ;;
    foo_bandcamp) echo "Bandcamp" ;;
  esac
}

# make_pkg DIR NAME VERSION: dist/NAME.fb2k-component, a zip holding
# mac/NAME.component/Contents/Info.plist with CFBundleShortVersionString=VERSION.
make_pkg() {
  local r="$1" n="$2" v="$3" st
  st="$(mktemp -d "$T/pkg.XXXX")"
  mkdir -p "$st/mac/$n.component/Contents/MacOS"
  cat > "$st/mac/$n.component/Contents/Info.plist" <<PL
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>CFBundleIdentifier</key>
	<string>com.foobar2000.test</string>
	<key>CFBundleShortVersionString</key>
	<string>$v</string>
</dict>
</plist>
PL
  echo "binary $n" > "$st/mac/$n.component/Contents/MacOS/$n"
  mkdir -p "$r/dist"
  rm -f "$r/dist/$n.fb2k-component"
  ( cd "$st" && zip -qr -X "$r/dist/$n.fb2k-component" "mac/$n.component" )
}

# make_repo DIR: a throwaway repo with the release scripts, version.h, CHANGELOGs,
# dist/ packages and the layout file, all at 1.0.0, one commit.
make_repo() {
  local r="$1" n
  mkdir -p "$r/Scripts/ci" "$r/shared" "$r/dist" "$r/layouts"
  "$REAL_GIT" -C "$r" init -q
  "$REAL_GIT" -C "$r" config user.name test
  "$REAL_GIT" -C "$r" config user.email test@example.invalid
  "$REAL_GIT" -C "$r" config commit.gpgsign false
  "$REAL_GIT" -C "$r" config tag.gpgsign false
  cp "$CI/release.sh" "$CI/release_lib.sh" "$CI/components.sh" "$r/Scripts/ci/" 2>/dev/null
  cat > "$r/shared/version.h" <<'VH'
#pragma once
#define LIBRARY_SHELL_VERSION "1.0.0"
#define PLAYER_BAR_VERSION "1.0.0"
#define ALBUM_GRID_VERSION "1.0.0"
#define MILKDROP_VISUALIZER_VERSION "1.0.0"
#define BANDCAMP_VERSION "1.0.0"
VH
  for n in $NAMES; do
    mkdir -p "$r/components/$n"
    printf '# %s Changelog\n\n## [1.0.0] - Unreleased\n\n- **%s**: first release.\n\n## Before the rename (as Old)\n\n### [Unreleased]\n- old entry\n' \
      "$(display_of "$n")" "$(display_of "$n")" > "$r/components/$n/CHANGELOG.md"
    make_pkg "$r" "$n" 1.0.0
  done
  echo "splitter horizontal style=thin" > "$r/layouts/foobar2000-mac-revamp-layout.txt"
  echo "dist/" > "$r/.gitignore"
  "$REAL_GIT" -C "$r" add -A
  "$REAL_GIT" -C "$r" commit -q -m "fixture"
}

# run_release DIR RELEASES_JSON DATE [args...]: runs release.sh in DIR with the shims.
# Output goes to $OUT, exit status to $RC, stub calls to $LOG.
run_release() {
  local r="$1" rel="$2" date="$3"; shift 3
  LOG="$r.log"; OUT="$r.out"; : > "$LOG"
  printf '%s\n' "$rel" > "$r.releases.json"
  ( cd "$r" && PATH="$T/bin:$PATH" STUB_LOG="$LOG" GH_RELEASES="$r.releases.json" \
      GH_TOKEN="${TEST_GH_TOKEN-dummy}" RELEASE_DATE="$date" GH_FAIL="${TEST_GH_FAIL:-}" \
      /bin/bash Scripts/ci/release.sh "$@" ) > "$OUT" 2>&1
  RC=$?
}

# line_of PATTERN FILE: line number of the first fixed-string match, or 0.
line_of() { local l; l="$(grep -nF -- "$1" "$2" | head -1 | cut -d: -f1)"; echo "${l:-0}"; }

FAILS=0
check() { # name, fn
  local n="$1"; shift
  if "$@"; then echo "PASS $n"; else echo "FAIL $n"; FAILS=$((FAILS+1)); fi
}

lib() { ( source "$CI/release_lib.sh" 2>/dev/null && "$@" ); }

CL="$T/CHANGELOG.md"
cat > "$CL" <<'MD'
# Fixture Changelog

## [Unreleased]

- unreleased entry

## [1.1.0] - 2026-12-09

- new thing
### Fixed
- a fix

## [1.0.0] - 2026-01-01

- old thing
MD

# --- release_lib.sh ----------------------------------------------------------
section_for_version() {
  local got
  got="$(lib changelog_section "$CL" 1.1.0)" || return 1
  [ "$got" = "$(printf -- '- new thing\n### Fixed\n- a fix')" ] || { echo "  got: $got"; return 1; }
  got="$(lib changelog_section "$CL" 1.0.0)" || return 1
  [ "$got" = "- old thing" ] || { echo "  got: $got"; return 1; }
}

falls_back_to_unreleased() {
  local got
  got="$(lib changelog_section "$CL" 2.0.0)" || return 1
  [ "$got" = "- unreleased entry" ] || { echo "  got: $got"; return 1; }
}

missing_section_fails() {
  local f="$T/missing.md" got r
  # A failure must come from the scripts' logic, not from their absence.
  [ -f "$CI/release_lib.sh" ] && [ -f "$CI/release.sh" ] || { echo "  scripts missing"; return 1; }
  printf '# X\n\n## [0.9.0]\n\n- older\n\n## Before the rename\n\n### [Unreleased]\n- nested\n' > "$f"
  got="$(lib changelog_section "$f" 1.0.0)" && return 1
  [ -z "$got" ] || { echo "  printed: $got"; return 1; }
  # An empty version section with no [Unreleased] also fails.
  printf '# X\n\n## [1.0.0] - Unreleased\n\n## [0.9.0]\n- older\n' > "$f"
  lib changelog_section "$f" 1.0.0 >/dev/null && return 1
  # release.sh fails on a missing section before any network call.
  r="$T/repo_missing"; make_repo "$r"
  printf '# Album Grid Changelog\n\n## [0.9.0]\n- older\n' > "$r/components/foo_album_grid/CHANGELOG.md"
  "$REAL_GIT" -C "$r" commit -q -am "drop section"
  run_release "$r" '[]' 2026.12.09
  [ "$RC" -ne 0 ] || { echo "  release.sh exited 0"; return 1; }
  grep -q '^gh ' "$LOG" && { echo "  gh was called"; return 1; }
  grep -q 'push' "$LOG" && return 1
  return 0
}

next_tag_same_day() {
  local got
  got="$(lib next_release_tag 2026.12.09 2026.12.09 2026.12.09.2 2026.12.08 foo_player_bar-v1.0.0)"
  [ "$got" = "2026.12.09.3" ] || { echo "  got: $got"; return 1; }
  got="$(lib next_release_tag 2026.12.09 2026.12.08 2026.12.08.2)"
  [ "$got" = "2026.12.09" ] || { echo "  got: $got"; return 1; }
  got="$(lib next_release_tag 2026.12.09)"
  [ "$got" = "2026.12.09" ] || { echo "  got: $got"; return 1; }
  got="$(lib next_release_tag 2026.12.09 2026.12.09)"
  [ "$got" = "2026.12.09.2" ] || { echo "  got: $got"; return 1; }
}

title_format() {
  local got
  got="$(lib release_title 2026-12-09 "Library Shell 1.0.0" "Player Bar 1.0.0")"
  [ "$got" = "2026-12-09: Library Shell 1.0.0, Player Bar 1.0.0" ] || { echo "  got: $got"; return 1; }
}

# --- release.sh --------------------------------------------------------------
nothing_new_exits_quietly() {
  local r="$T/repo_nothing" n
  make_repo "$r"
  for n in $NAMES; do "$REAL_GIT" -C "$r" tag "$n-v1.0.0"; done
  run_release "$r" '[]' 2026.12.09
  [ "$RC" -eq 0 ] || { cat "$OUT"; return 1; }
  grep -q '^nothing to release$' "$OUT" || { cat "$OUT"; return 1; }
  [ ! -s "$LOG" ] || { echo "  stub calls:"; cat "$LOG"; return 1; }
}

unbumped_component_reuses_published_asset() {
  # Release 2026.12.09 at commit A shipped all five at 1.0.0. Commit B bumps only
  # Library Shell to 1.1.0, so the other four files come from 2026.12.09.
  local r="$T/repo_unbumped" a n
  make_repo "$r"
  a="$("$REAL_GIT" -C "$r" rev-parse HEAD)"
  "$REAL_GIT" -C "$r" tag 2026.12.09
  for n in $NAMES; do "$REAL_GIT" -C "$r" tag "$n-v1.0.0"; done
  sed -i '' 's/^#define LIBRARY_SHELL_VERSION "1.0.0"/#define LIBRARY_SHELL_VERSION "1.1.0"/' "$r/shared/version.h"
  printf '# Library Shell Changelog\n\n## [1.1.0] - Unreleased\n\n- **Thing**: new.\n\n## [1.0.0]\n- first\n' \
    > "$r/components/foo_library_shell/CHANGELOG.md"
  make_pkg "$r" foo_library_shell 1.1.0
  "$REAL_GIT" -C "$r" commit -q -am "bump library shell"
  run_release "$r" "[{\"tagName\":\"2026.12.09\",\"isDraft\":false,\"targetCommitish\":\"$a\"}]" 2026.12.10
  [ "$RC" -eq 0 ] || { cat "$OUT"; return 1; }
  for n in foo_player_bar foo_album_grid foo_vis_milkdrop foo_bandcamp; do
    grep -qF "gh release download 2026.12.09 -p $n.fb2k-component" "$LOG" || { cat "$LOG"; return 1; }
  done
  grep -F 'gh release create 2026.12.10 ' "$LOG" | grep -qF 'foo_player_bar.fb2k-component' || { cat "$LOG"; return 1; }
  grep -F 'gh release create' "$LOG" | grep -qF -- '--title 2026-12-10: Library Shell 1.1.0 ' || { cat "$LOG"; return 1; }
  grep -F 'gh release create' "$LOG" | grep -qF 'Player Bar 1.0.0' && { echo "  title names the unbumped component"; return 1; }
  [ "$(grep -c 'git push' "$LOG")" -eq 1 ] || { cat "$LOG"; return 1; }
  grep -qxF 'git push --atomic origin refs/tags/foo_library_shell-v1.1.0' "$LOG" || { cat "$LOG"; return 1; }
  return 0
}

resume_after_tag_push_failure() {
  local r="$T/repo_resume" h n
  make_repo "$r"
  h="$("$REAL_GIT" -C "$r" rev-parse HEAD)"
  "$REAL_GIT" -C "$r" tag 2026.12.09
  run_release "$r" "[{\"tagName\":\"2026.12.09\",\"isDraft\":false,\"targetCommitish\":\"$h\"}]" 2026.12.09
  [ "$RC" -eq 0 ] || { cat "$OUT"; return 1; }
  grep -qF 'release create' "$LOG" && { echo "  created a duplicate release"; return 1; }
  grep -qF 'release delete' "$LOG" && return 1
  for n in $NAMES; do
    grep -F 'git push --atomic origin' "$LOG" | grep -qF "refs/tags/$n-v1.0.0" || { cat "$LOG"; return 1; }
    [ "$("$REAL_GIT" -C "$r" rev-parse "refs/tags/$n-v1.0.0" 2>/dev/null)" = "$h" ] || return 1
  done
  return 0
}

stale_draft_is_replaced() {
  local r="$T/repo_draft" h d c e p
  make_repo "$r"
  h="$("$REAL_GIT" -C "$r" rev-parse HEAD)"
  run_release "$r" "[{\"tagName\":\"2026.12.09\",\"isDraft\":true,\"targetCommitish\":\"$h\"}]" 2026.12.09
  [ "$RC" -eq 0 ] || { cat "$OUT"; return 1; }
  d="$(line_of 'gh release delete 2026.12.09' "$LOG")"
  c="$(line_of 'gh release create 2026.12.09 ' "$LOG")"
  e="$(line_of 'gh release edit 2026.12.09 --draft=false --latest' "$LOG")"
  p="$(line_of 'git push --atomic origin' "$LOG")"
  [ "$d" -gt 0 ] && [ "$c" -gt "$d" ] && [ "$e" -gt "$c" ] && [ "$p" -gt "$e" ] || { cat "$LOG"; return 1; }
  grep -F 'gh release create' "$LOG" | grep -qF -- '--draft' || return 1
  grep -F 'gh release create' "$LOG" | grep -qF "foobar2000-mac-revamp-layout.txt" || return 1
}

dry_run_publishes_nothing() {
  local r="$T/repo_dry" n
  make_repo "$r"
  TEST_GH_TOKEN="" run_release "$r" '[]' 2026.12.09 --dry-run
  [ "$RC" -eq 0 ] || { cat "$OUT"; return 1; }
  grep -qE 'release create|release edit|push' "$LOG" && { cat "$LOG"; return 1; }
  grep -q '^gh ' "$LOG" && { echo "  gh was called:"; cat "$LOG"; return 1; }
  grep -qF '2026.12.09' "$OUT" || return 1
  grep -qF '2026-12-09: Library Shell 1.0.0, Player Bar 1.0.0, Album Grid 1.0.0, MilkDrop Visualizer 1.0.0, Bandcamp 1.0.0' "$OUT" || { cat "$OUT"; return 1; }
  for n in $NAMES; do
    grep -qF "$n.fb2k-component" "$OUT" || return 1
    "$REAL_GIT" -C "$r" rev-parse -q --verify "refs/tags/$n-v1.0.0" >/dev/null && return 1
  done
  return 0
}

view_failure_at_dated_head_dies() {
  # A date tag at HEAD means a release was published there; if gh cannot confirm
  # it, the run must stop rather than create a second release.
  local r="$T/repo_viewfail"
  make_repo "$r"
  "$REAL_GIT" -C "$r" tag 2026.12.09
  TEST_GH_FAIL=view run_release "$r" '[]' 2026.12.09
  [ "$RC" -ne 0 ] || { echo "  exited 0"; cat "$OUT"; return 1; }
  grep -qE 'release create|release delete|release edit|push' "$LOG" && { cat "$LOG"; return 1; }
  return 0
}

list_failure_dies() {
  local r="$T/repo_listfail"
  make_repo "$r"
  TEST_GH_FAIL=list run_release "$r" '[]' 2026.12.09
  [ "$RC" -ne 0 ] || { echo "  exited 0"; cat "$OUT"; return 1; }
  grep -qF 'gh release list' "$LOG" || { echo "  list never called"; cat "$LOG"; return 1; }
  grep -qE 'release create|release edit|push' "$LOG" && { cat "$LOG"; return 1; }
  return 0
}

orphan_dated_release_gets_tags_on_next_push() {
  # Run A published 2026.12.09 at commit A, then its tag push failed. The next
  # push (commit B, same versions) tags commit A instead of releasing again.
  local r="$T/repo_orphan" a n
  make_repo "$r"
  a="$("$REAL_GIT" -C "$r" rev-parse HEAD)"
  "$REAL_GIT" -C "$r" tag 2026.12.09
  echo "docs" > "$r/README.md"
  "$REAL_GIT" -C "$r" add README.md
  "$REAL_GIT" -C "$r" commit -q -m "later work"
  run_release "$r" "[{\"tagName\":\"2026.12.09\",\"isDraft\":false,\"targetCommitish\":\"$a\"}]" 2026.12.10
  [ "$RC" -eq 0 ] || { cat "$OUT"; return 1; }
  grep -qE 'release create|release delete|release edit' "$LOG" && { cat "$LOG"; return 1; }
  grep -q '^nothing to release$' "$OUT" || { cat "$OUT"; return 1; }
  for n in $NAMES; do
    grep -F 'git push --atomic origin' "$LOG" | grep -qF "refs/tags/$n-v1.0.0" || { cat "$LOG"; return 1; }
    [ "$("$REAL_GIT" -C "$r" rev-parse "refs/tags/$n-v1.0.0" 2>/dev/null)" = "$a" ] || { echo "  $n tag not at A"; return 1; }
  done
  return 0
}

orphan_plus_bump_ships_all_five() {
  # Release 2026.12.09 at commit A shipped all five, but its component tags were
  # never pushed. Commit B bumps Library Shell to 1.1.0. The four adopted
  # components' files must come from 2026.12.09 into the new release.
  local r="$T/repo_orphanbump" a n create
  make_repo "$r"
  a="$("$REAL_GIT" -C "$r" rev-parse HEAD)"
  "$REAL_GIT" -C "$r" tag 2026.12.09
  sed -i '' 's/^#define LIBRARY_SHELL_VERSION "1.0.0"/#define LIBRARY_SHELL_VERSION "1.1.0"/' "$r/shared/version.h"
  printf '# Library Shell Changelog\n\n## [1.1.0] - Unreleased\n\n- **Thing**: new.\n' \
    > "$r/components/foo_library_shell/CHANGELOG.md"
  make_pkg "$r" foo_library_shell 1.1.0
  "$REAL_GIT" -C "$r" commit -q -am "bump library shell"
  run_release "$r" "[{\"tagName\":\"2026.12.09\",\"isDraft\":false,\"targetCommitish\":\"$a\"}]" 2026.12.10
  [ "$RC" -eq 0 ] || { cat "$OUT"; return 1; }
  for n in foo_player_bar foo_album_grid foo_vis_milkdrop foo_bandcamp; do
    grep -qF "gh release download 2026.12.09 -p $n.fb2k-component" "$LOG" || { cat "$LOG"; return 1; }
    [ "$("$REAL_GIT" -C "$r" rev-parse "refs/tags/$n-v1.0.0" 2>/dev/null)" = "$a" ] || return 1
  done
  create="$(grep -F 'gh release create 2026.12.10 ' "$LOG")" || { cat "$LOG"; return 1; }
  for n in $NAMES; do
    printf '%s\n' "$create" | grep -qF "/$n.fb2k-component" || { echo "  $n missing: $create"; return 1; }
  done
  printf '%s\n' "$create" | grep -qF "/foobar2000-mac-revamp-layout.txt" || return 1
  grep -qxF 'git push --atomic origin refs/tags/foo_library_shell-v1.1.0' "$LOG" || { cat "$LOG"; return 1; }
  return 0
}

stale_dist_version_dies() {
  local r="$T/repo_staledist"
  make_repo "$r"
  make_pkg "$r" foo_album_grid 0.9.0
  run_release "$r" '[]' 2026.12.09
  [ "$RC" -ne 0 ] || { echo "  exited 0"; cat "$OUT"; return 1; }
  grep -q 'foo_album_grid' "$OUT" || { cat "$OUT"; return 1; }
  grep -q '^gh ' "$LOG" && { echo "  gh was called"; cat "$LOG"; return 1; }
  grep -q 'push' "$LOG" && return 1
  return 0
}

check section_for_version section_for_version
check falls_back_to_unreleased falls_back_to_unreleased
check missing_section_fails missing_section_fails
check next_tag_same_day next_tag_same_day
check title_format title_format
check nothing_new_exits_quietly nothing_new_exits_quietly
check unbumped_component_reuses_published_asset unbumped_component_reuses_published_asset
check resume_after_tag_push_failure resume_after_tag_push_failure
check stale_draft_is_replaced stale_draft_is_replaced
check dry_run_publishes_nothing dry_run_publishes_nothing
check view_failure_at_dated_head_dies view_failure_at_dated_head_dies
check list_failure_dies list_failure_dies
check orphan_dated_release_gets_tags_on_next_push orphan_dated_release_gets_tags_on_next_push
check stale_dist_version_dies stale_dist_version_dies
check orphan_plus_bump_ships_all_five orphan_plus_bump_ships_all_five

echo ""
if [ "$FAILS" -eq 0 ]; then echo "ALL PASS"; else echo "$FAILS FAILED"; exit 1; fi
