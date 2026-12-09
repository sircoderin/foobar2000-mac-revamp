#!/bin/bash
#
# setup_sdk.sh - download, verify, extract and build the foobar2000 SDK libraries.
#
# Usage: Scripts/ci/setup_sdk.sh [--dest DIR] [--check]   (default DIR: the repo root)
#
# Result: DIR/SDK-2025-03-07/ with its five static libraries built universal
# (arm64 + x86_64) at the paths the component project generators link against.
# Skips everything when all five libraries already exist. Reuses an already
# extracted SDK; otherwise downloads into a fresh temp dir and checks the archive
# against Scripts/ci/sdk.sha256 before extracting.
# --check downloads and builds nothing: exit 0 when all five libraries exist, 1 otherwise.
#
# components/<name>/Scripts/build.sh runs this when --check fails, so the first
# component build sets up the SDK. This is the one place that calls xcodebuild
# directly: components build only through components/<name>/Scripts/build.sh.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"

SDK_NAME="SDK-2025-03-07"
SDK_URL="https://www.foobar2000.org/downloads/$SDK_NAME.7z"
ARCHIVE="$SDK_NAME.7z"
# The SDK projects say 11.0, which current Xcode rejects; match the components.
DEPLOYMENT_TARGET="12.0"

DEST="$REPO_ROOT"
CHECK_ONLY=0
while [ $# -gt 0 ]; do
  case "$1" in
    --dest) [ $# -ge 2 ] || { echo "error: --dest needs a directory" >&2; exit 1; }; DEST="$2"; shift 2 ;;
    --check) CHECK_ONLY=1; shift ;;
    -h|--help) sed -n '3,16p' "$0"; exit 0 ;;
    *) echo "error: unknown option: $1" >&2; exit 1 ;;
  esac
done
mkdir -p "$DEST"
DEST="$(cd "$DEST" && pwd)"
SDK_DIR="$DEST/$SDK_NAME"

# project|target|library, relative to SDK_DIR. Library paths match
# components/*/Scripts/generate_xcode_project.rb.
PROJECTS="
pfc/pfc.xcodeproj|pfc-Mac|pfc/build/Release/libpfc-Mac.a
foobar2000/SDK/foobar2000_SDK.xcodeproj|foobar2000_SDK|foobar2000/SDK/build/Release/libfoobar2000_SDK.a
foobar2000/shared/shared.xcodeproj|shared|foobar2000/shared/build/Release/libshared.a
foobar2000/helpers/foobar2000_SDK_helpers.xcodeproj|foobar2000_SDK_helpers|foobar2000/helpers/build/Release/libfoobar2000_SDK_helpers.a
foobar2000/foobar2000_component_client/foobar2000_component_client.xcodeproj|foobar2000_component_client|foobar2000/foobar2000_component_client/build/Release/libfoobar2000_component_client.a
"

die() { echo "error: $*" >&2; exit 1; }

all_libs_exist() {
  local line lib
  for line in $PROJECTS; do
    lib="${line##*|}"
    [ -f "$SDK_DIR/$lib" ] || return 1
  done
}

verify_libs() {
  local line lib info bad=0
  for line in $PROJECTS; do
    lib="${line##*|}"
    if [ ! -f "$SDK_DIR/$lib" ]; then
      echo "MISSING $lib" >&2; bad=1; continue
    fi
    info="$(lipo -info "$SDK_DIR/$lib")"
    echo "$info"
    case "$info" in
      *arm64*) ;;
      *) echo "NOT UNIVERSAL (no arm64): $lib" >&2; bad=1 ;;
    esac
    case "$info" in
      *x86_64*) ;;
      *) echo "NOT UNIVERSAL (no x86_64): $lib" >&2; bad=1 ;;
    esac
  done
  return $bad
}

if [ "$CHECK_ONLY" = 1 ]; then
  if all_libs_exist; then exit 0; else exit 1; fi
fi

if all_libs_exist; then
  echo "==> SDK libraries already built in $SDK_DIR; skipping."
  verify_libs || die "existing SDK libraries are not all universal"
  exit 0
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

if [ -f "$SDK_DIR/pfc/pfc.xcodeproj/project.pbxproj" ]; then
  echo "==> Using the SDK already extracted at $SDK_DIR"
else
  [ ! -e "$SDK_DIR" ] || die "$SDK_DIR exists but is not an extracted SDK; remove it first"
  echo "==> Downloading $SDK_URL"
  curl -fsSL --retry 3 -o "$WORK/$ARCHIVE" "$SDK_URL"
  ( cd "$WORK" && shasum -a 256 -c "$SCRIPT_DIR/sdk.sha256" ) || die "SDK checksum mismatch"

  # The archive has pfc/, foobar2000/, libPPUI/ at its top level (no wrapper dir).
  echo "==> Extracting"
  mkdir -p "$WORK/x"
  if tar -xf "$WORK/$ARCHIVE" -C "$WORK/x" 2>/dev/null; then
    :
  elif command -v 7z >/dev/null 2>&1 && 7z x -y -o"$WORK/x" "$WORK/$ARCHIVE" >/dev/null; then
    :
  elif command -v 7zz >/dev/null 2>&1 && 7zz x -y -o"$WORK/x" "$WORK/$ARCHIVE" >/dev/null; then
    :
  else
    die "cannot extract $ARCHIVE (tried tar, 7z, 7zz)"
  fi
  [ -f "$WORK/x/pfc/pfc.xcodeproj/project.pbxproj" ] && [ -d "$WORK/x/foobar2000" ] \
    || die "unexpected archive layout (no pfc/ and foobar2000/ at the top)"
  mv "$WORK/x" "$SDK_DIR"
fi

for line in $PROJECTS; do
  proj="${line%%|*}"
  rest="${line#*|}"
  target="${rest%%|*}"
  proj_dir="$SDK_DIR/$(dirname "$proj")"
  log="$WORK/$target.log"
  echo "==> Building $target"
  if ! ( cd "$proj_dir" && xcodebuild -project "$(basename "$proj")" -target "$target" \
           -configuration Release ARCHS="arm64 x86_64" ONLY_ACTIVE_ARCH=NO \
           MACOSX_DEPLOYMENT_TARGET="$DEPLOYMENT_TARGET" SYMROOT="$proj_dir/build" build ) > "$log" 2>&1; then
    grep -E "error:" "$log" || true
    tail -30 "$log"
    die "building $target failed"
  fi
done

echo "==> Verifying libraries"
verify_libs || die "SDK libraries missing or not universal"
echo "==> SDK ready: $SDK_DIR"
