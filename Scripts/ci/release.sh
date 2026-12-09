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
LAYOUT="layouts/foobar2000-mac-revamp-layout.txt"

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

# newest_date_tag_in_history: the newest release (date) tag reachable from HEAD.
newest_date_tag_in_history() {
  git tag --merged HEAD | grep -E "$DATE_TAG_RE" \
    | sort -t. -k1,1n -k2,2n -k3,3n -k4,4n | tail -1 || true
}

# version_at REF NAME: NAME's version in shared/version.h at REF.
version_at() {
  local macro
  macro="$(version_macro "$2")" || return 1
  git show "$1:shared/version.h" 2>/dev/null \
    | sed -n "s/^#define $macro \"\([^\"]*\)\".*/\1/p" | head -1
}

# require_published TAG: dies unless gh confirms TAG is a published release.
# A date tag exists only because GitHub created it on publish, so any doubt
# (gh error, draft, missing) stops the run instead of risking a second release.
require_published() {
  local is_draft
  is_draft="$(gh release view "$1" --json isDraft --jq .isDraft)" \
    || die "tag $1 exists but 'gh release view $1' failed; refusing to continue (if its release was deleted by hand, delete the stray tag $1: it blocks every later run)"
  [ "$is_draft" = false ] || die "tag $1 exists but its release is not published (isDraft=$is_draft); if its release was deleted by hand, delete the stray tag $1: it blocks every later run"
}

# packaged_version NAME: CFBundleShortVersionString inside dist/NAME.fb2k-component.
packaged_version() {
  local plist="$WORK/$1.Info.plist"
  unzip -p "dist/$1.fb2k-component" "mac/$1.component/Contents/Info.plist" > "$plist" 2>/dev/null \
    || return 1
  plutil -extract CFBundleShortVersionString raw -o - "$plist" 2>/dev/null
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

# --- Orphaned release: an earlier run published a release reachable from HEAD
# but failed to push its component tags. A NEW component whose version there
# equals its version now was in that release: tag that commit, don't release again.
# Its file is then reused from that release like any unchanged component's.
LAST_DATE_TAG="$(newest_date_tag_in_history)"
ADOPT_TAGS=()
ADOPTED=()
if [ -n "$LAST_DATE_TAG" ]; then
  REMAIN=()
  for n in "${NEW[@]}"; do
    v="$(component_version "$n")"
    if [ "$(version_at "$LAST_DATE_TAG" "$n")" = "$v" ]; then
      ADOPT_TAGS+=("$n-v$v")
      ADOPTED+=("$n")
    else
      REMAIN+=("$n")
    fi
  done
  NEW=(${REMAIN[@]+"${REMAIN[@]}"})
fi
LAST_DATE_SHA=""
[ -z "$LAST_DATE_TAG" ] || LAST_DATE_SHA="$(git rev-parse "$LAST_DATE_TAG^{commit}")"

# --- 3. Notes (a missing section fails here, before any network call) --------
NOTES="$WORK/notes.md"
: > "$NOTES"
TITLE_ITEMS=()
NEW_TAGS=()
for n in ${NEW[@]+"${NEW[@]}"}; do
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
TITLE=""
[ "${#NEW[@]}" -eq 0 ] || TITLE="$(release_title "$DATE_DASHED" "${TITLE_ITEMS[@]}")"

# --- 4. Assets: local checks first, downloads after ---------------------------
ASSETS_DIR="$WORK/assets"
mkdir -p "$ASSETS_DIR"
ASSET_LINES=()
for n in ${NEW[@]+"${NEW[@]}"}; do
  [ -f "dist/$n.fb2k-component" ] || die "dist/$n.fb2k-component is missing (run build_all.sh)"
  v="$(component_version "$n")"
  pv="$(packaged_version "$n")" || die "dist/$n.fb2k-component has no readable mac/$n.component/Contents/Info.plist"
  [ "$pv" = "$v" ] || die "dist/$n.fb2k-component is version $pv but shared/version.h says $v (stale dist/? run build_all.sh)"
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
# Adopted components join OLD with the orphaned release as their source; their
# tags don't exist locally yet, so date_tag_of cannot find it for them.
if [ "${#ADOPTED[@]}" -gt 0 ]; then
  for n in "${ADOPTED[@]}"; do
    OLD+=("$n")
    OLD_SOURCES+=("$LAST_DATE_TAG")
    ASSET_LINES+=("$n.fb2k-component  (from release $LAST_DATE_TAG)")
  done
fi
ASSET_LINES+=("$(basename "$LAYOUT")  ($LAYOUT)")

if [ "$DRY_RUN" = true ]; then
  if [ "${#ADOPT_TAGS[@]}" -gt 0 ]; then
    echo "orphaned release $LAST_DATE_TAG: would tag ${ADOPT_TAGS[*]} at $LAST_DATE_SHA"
  fi
  if [ "${#NEW[@]}" -eq 0 ]; then
    echo "nothing to release"
    exit 0
  fi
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

# --- Network from here on. Every gh failure stops the run. -------------------
HEAD_DATE_TAGS=()
while IFS= read -r t; do
  [ -n "$t" ] && HEAD_DATE_TAGS+=("$t")
done <<EOT
$(git tag --points-at HEAD | grep -E "$DATE_TAG_RE" || true)
EOT
if [ "${#HEAD_DATE_TAGS[@]}" -gt 0 ]; then
  for t in "${HEAD_DATE_TAGS[@]}"; do require_published "$t"; done
fi

if [ "${#ADOPT_TAGS[@]}" -gt 0 ]; then
  require_published "$LAST_DATE_TAG"
  echo "Release $LAST_DATE_TAG is published but lacks component tags; tagging its commit."
  ADOPT_REFS=()
  for t in "${ADOPT_TAGS[@]}"; do
    git -c tag.gpgSign=false tag "$t" "$LAST_DATE_SHA"
    ADOPT_REFS+=("refs/tags/$t")
  done
  git push --atomic origin "${ADOPT_REFS[@]}"
  echo "Pushed tags: ${ADOPT_TAGS[*]}"
fi

if [ "${#NEW[@]}" -eq 0 ]; then
  echo "nothing to release"
  exit 0
fi

# A published release at HEAD covers every version at HEAD, so anything still
# NEW here means the state is inconsistent: never create a second release.
if [ "${#HEAD_DATE_TAGS[@]}" -gt 0 ]; then
  die "HEAD already has release ${HEAD_DATE_TAGS[*]} but ${NEW[*]} still look new; refusing to release again"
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

# --- 5. Publish ------------------------------------------------------------------
EXISTING=()
while IFS= read -r t; do
  [ -n "$t" ] && EXISTING+=("$t")
done <<EOT
$(git tag -l | grep -E "$DATE_TAG_RE" || true)
EOT
RELEASES="$(gh release list --limit 1000 --json tagName,isDraft --jq '.[] | "\(.tagName) \(.isDraft)"')" \
  || die "'gh release list' failed; refusing to continue"
while read -r t is_draft; do
  [ -n "$t" ] || continue
  if [ "$is_draft" = true ]; then
    target="$(gh release view "$t" --json targetCommitish --jq .targetCommitish </dev/null)" \
      || die "'gh release view $t' failed; refusing to continue"
    if [ "$target" = "$HEAD_SHA" ]; then
      echo "Deleting draft release $t left at HEAD by an earlier run."
      gh release delete "$t" --yes </dev/null
      continue
    fi
  fi
  EXISTING+=("$t")
done <<EOT
$RELEASES
EOT

TAG="$(next_release_tag "$DATE_DOTTED" ${EXISTING[@]+"${EXISTING[@]}"})"
ASSET_FILES=()
for f in "$ASSETS_DIR"/*; do ASSET_FILES+=("$f"); done
echo "Creating release $TAG: $TITLE"
gh release create "$TAG" --draft --target "$HEAD_SHA" --title "$TITLE" \
  --notes-file "$NOTES" "${ASSET_FILES[@]}"
gh release edit "$TAG" --draft=false --latest

# --- 6. Component tags ---------------------------------------------------------
NEW_REFS=()
for t in "${NEW_TAGS[@]}"; do
  git -c tag.gpgSign=false tag "$t" "$HEAD_SHA"
  NEW_REFS+=("refs/tags/$t")
done
git push --atomic origin "${NEW_REFS[@]}"
echo "Pushed tags: ${NEW_TAGS[*]}"
