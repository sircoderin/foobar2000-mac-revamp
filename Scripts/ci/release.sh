#!/bin/bash
#
# release.sh - publish one GitHub release for every component whose version is new.
#
# Usage: Scripts/ci/release.sh [--dry-run]
#
# A component is new when tag <name>-v<version> does not exist. Needs all tags
# fetched (fetch-depth 0 in CI), dist/ filled by build_all.sh, and GH_TOKEN
# (except with --dry-run, which prints the plan and calls neither gh nor git push).
#
# Safe to re-run: a release already published at HEAD is reused (only the
# component tags are pushed), and a draft left at HEAD by a failed run is replaced.
#
# RELEASE_DATE=YYYY.MM.DD overrides today's (UTC) date; tests use it.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
CI_REPO_ROOT="$REPO_ROOT"
# shellcheck source=components.sh
source "$SCRIPT_DIR/components.sh"
# shellcheck source=release_lib.sh
source "$SCRIPT_DIR/release_lib.sh"

DATE_TAG_RE='^[0-9]{4}\.[0-9]{2}\.[0-9]{2}(\.[0-9]+)?$'
LAYOUT="layouts/foobar2000-mac-shell-layout.txt"

die() { echo "error: $*" >&2; exit 1; }
warn() {
  if [ "${GITHUB_ACTIONS:-}" = true ]; then echo "::warning::$*"; else echo "warning: $*" >&2; fi
}

DRY_RUN=false
while [ $# -gt 0 ]; do
  case "$1" in
    --dry-run) DRY_RUN=true; shift ;;
    -h|--help) sed -n '3,15p' "$0"; exit 0 ;;
    *) die "unknown option: $1" ;;
  esac
done

cd "$REPO_ROOT"

if [ "$DRY_RUN" = false ] && [ -z "${GH_TOKEN:-}" ]; then
  die "GH_TOKEN is not set (use --dry-run to only print the plan)"
fi

DATE_DOTTED="${RELEASE_DATE:-$(date -u +%Y.%m.%d)}"
echo "$DATE_DOTTED" | grep -Eq '^[0-9]{4}\.[0-9]{2}\.[0-9]{2}$' || die "bad date: $DATE_DOTTED"
DATE_DASHED="$(echo "$DATE_DOTTED" | tr . -)"
HEAD_SHA="$(git rev-parse HEAD)"

# date_tag_of COMMITISH: a release (date) tag on that commit, if any.
date_tag_of() {
  git tag --points-at "$1" | grep -E "$DATE_TAG_RE" | head -1 || true
}

# --- 1-2. What is new --------------------------------------------------------
NEW=()
OLD=()
for n in "${COMPONENTS[@]}"; do
  v="$(component_version "$n")"
  tag="$n-v$v"
  if git rev-parse -q --verify "refs/tags/$tag" >/dev/null; then
    OLD+=("$n")
    if ! git diff --quiet "$tag" HEAD -- "components/$n"; then
      warn "components/$n changed since $tag without a version bump; releasing the $tag build"
    fi
  else
    NEW+=("$n")
  fi
done

if [ "${#NEW[@]}" -eq 0 ]; then
  echo "nothing to release"
  exit 0
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

# --- 3. Notes (a missing section fails here, before any network call) --------
NOTES="$WORK/notes.md"
: > "$NOTES"
TITLE_ITEMS=()
NEW_TAGS=()
for n in "${NEW[@]}"; do
  v="$(component_version "$n")"
  d="$(display_name "$n")"
  section="$(changelog_section "components/$n/CHANGELOG.md" "$v")" \
    || die "components/$n/CHANGELOG.md has no '## [$v]' or '## [Unreleased]' section"
  printf '## %s %s\n\n%s\n\n' "$d" "$v" "$section" >> "$NOTES"
  TITLE_ITEMS+=("$d $v")
  NEW_TAGS+=("$n-v$v")
done
{
  echo "## Versions"
  echo ""
  echo "| Component | Version |"
  echo "|---|---|"
  for n in "${COMPONENTS[@]}"; do
    echo "| $(display_name "$n") | $(component_version "$n") |"
  done
} >> "$NOTES"
TITLE="$(release_title "$DATE_DASHED" "${TITLE_ITEMS[@]}")"

# --- 4. Assets: local checks first, downloads after ---------------------------
ASSETS_DIR="$WORK/assets"
mkdir -p "$ASSETS_DIR"
ASSET_LINES=()
for n in "${NEW[@]}"; do
  [ -f "dist/$n.fb2k-component" ] || die "dist/$n.fb2k-component is missing (run build_all.sh)"
  ASSET_LINES+=("$n.fb2k-component  (this build: dist/$n.fb2k-component)")
done
[ -f "$LAYOUT" ] || die "$LAYOUT is missing"

OLD_SOURCES=()
if [ "${#OLD[@]}" -gt 0 ]; then
  for n in "${OLD[@]}"; do
    tag="$n-v$(component_version "$n")"
    src="$(date_tag_of "$tag^{commit}")"
    [ -n "$src" ] || die "no release tag on the commit of $tag, so its $n.fb2k-component cannot be reused"
    OLD_SOURCES+=("$src")
    ASSET_LINES+=("$n.fb2k-component  (from release $src)")
  done
fi
ASSET_LINES+=("$(basename "$LAYOUT")  ($LAYOUT)")

if [ "$DRY_RUN" = true ]; then
  EXISTING=()
  while IFS= read -r t; do EXISTING+=("$t"); done < <(git tag -l | grep -E "$DATE_TAG_RE" || true)
  TAG="$(next_release_tag "$DATE_DOTTED" ${EXISTING[@]+"${EXISTING[@]}"})"
  echo "Release plan (dry run: nothing is published)"
  echo ""
  for n in "${NEW[@]}"; do echo "new: $n $(component_version "$n")"; done
  if [ "${#OLD[@]}" -gt 0 ]; then
    for n in "${OLD[@]}"; do echo "unchanged: $n $(component_version "$n")"; done
  fi
  echo ""
  echo "tag: $TAG"
  echo "title: $TITLE"
  echo ""
  echo "notes:"
  echo "--------"
  cat "$NOTES"
  echo "--------"
  echo ""
  echo "assets:"
  for a in "${ASSET_LINES[@]}"; do echo "  $a"; done
  echo ""
  echo "component tags at HEAD ($HEAD_SHA): ${NEW_TAGS[*]}"
  exit 0
fi

for n in "${NEW[@]}"; do cp "dist/$n.fb2k-component" "$ASSETS_DIR/"; done
cp "$LAYOUT" "$ASSETS_DIR/"
if [ "${#OLD[@]}" -gt 0 ]; then
  i=0
  for n in "${OLD[@]}"; do
    gh release download "${OLD_SOURCES[$i]}" -p "$n.fb2k-component" -D "$ASSETS_DIR"
    [ -f "$ASSETS_DIR/$n.fb2k-component" ] \
      || die "release ${OLD_SOURCES[$i]} has no $n.fb2k-component"
    i=$((i + 1))
  done
fi

# --- 5. Publish (or reuse a release already published at HEAD) ---------------
PUBLISHED=""
while IFS= read -r t; do
  [ -n "$t" ] || continue
  if [ "$(gh release view "$t" --json isDraft --jq .isDraft 2>/dev/null || true)" = false ]; then
    PUBLISHED="$t"
    break
  fi
done < <(git tag --points-at HEAD | grep -E "$DATE_TAG_RE" || true)

if [ -n "$PUBLISHED" ]; then
  echo "Release $PUBLISHED is already published at HEAD; only pushing component tags."
else
  EXISTING=()
  while IFS= read -r t; do EXISTING+=("$t"); done < <(git tag -l | grep -E "$DATE_TAG_RE" || true)
  while read -r t is_draft; do
    [ -n "$t" ] || continue
    if [ "$is_draft" = true ] \
       && [ "$(gh release view "$t" --json targetCommitish --jq .targetCommitish)" = "$HEAD_SHA" ]; then
      echo "Deleting draft release $t left at HEAD by an earlier run."
      gh release delete "$t" --yes
    else
      EXISTING+=("$t")
    fi
  done < <(gh release list --limit 1000 --json tagName,isDraft --jq '.[] | "\(.tagName) \(.isDraft)"')

  TAG="$(next_release_tag "$DATE_DOTTED" ${EXISTING[@]+"${EXISTING[@]}"})"
  ASSET_FILES=()
  for f in "$ASSETS_DIR"/*; do ASSET_FILES+=("$f"); done
  echo "Creating release $TAG: $TITLE"
  gh release create "$TAG" --draft --target "$HEAD_SHA" --title "$TITLE" \
    --notes-file "$NOTES" "${ASSET_FILES[@]}"
  gh release edit "$TAG" --draft=false --latest
fi

# --- 6. Component tags ---------------------------------------------------------
for t in "${NEW_TAGS[@]}"; do
  git -c tag.gpgSign=false tag "$t" "$HEAD_SHA"
done
git push --atomic origin "${NEW_TAGS[@]}"
echo "Pushed tags: ${NEW_TAGS[*]}"
