#!/bin/bash
#
# build_all.sh - build, test and package all five components.
#
# Usage: Scripts/ci/build_all.sh
#
# Runs each component's Scripts/build.sh --release --regenerate (its unit tests
# gate the build). A build counts only if it exits 0 and prints BUILD SUCCEEDED.
# When all five pass, writes dist/<name>.fb2k-component, a zip whose entries all
# start with mac/<name>.component/. Never installs anything.
#
# The SDK is found as the build scripts find it: FB2K_SDK_PATH, else
# SDK-2025-03-07/ at the repo root (see Scripts/ci/setup_sdk.sh).

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
CI_REPO_ROOT="$REPO_ROOT"
# shellcheck source=components.sh
source "$SCRIPT_DIR/components.sh"

DIST="$REPO_ROOT/dist"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

FAILED=""
for n in "${COMPONENTS[@]}"; do
  echo ""
  echo "######## $n ($(display_name "$n") $(component_version "$n"))"
  log="$WORK/$n.log"
  set +e
  "$REPO_ROOT/components/$n/Scripts/build.sh" --release --regenerate 2>&1 | tee "$log"
  rc=${PIPESTATUS[0]}
  set -e
  if [ "$rc" -ne 0 ] || ! grep -q "BUILD SUCCEEDED" "$log"; then
    FAILED="$FAILED $n"
  fi
done

echo ""
if [ -n "$FAILED" ]; then
  echo "==> build_all: FAILED:$FAILED (nothing packaged)"
  exit 1
fi

mkdir -p "$DIST"
for n in "${COMPONENTS[@]}"; do
  comp="$REPO_ROOT/components/$n/build/Release/$n.component"
  [ -d "$comp" ] || { echo "error: $comp not found" >&2; exit 1; }
  stage="$WORK/stage-$n"
  mkdir -p "$stage/mac"
  ditto "$comp" "$stage/mac/$n.component"
  out="$DIST/$n.fb2k-component"
  rm -f "$out"
  # Naming only mac/<n>.component keeps a bare "mac/" entry out of the zip.
  ( cd "$stage" && zip -qry -X "$out" "mac/$n.component" )
  entries="$(unzip -Z1 "$out")"
  [ -n "$entries" ] || { echo "error: $out is empty" >&2; exit 1; }
  if printf '%s\n' "$entries" | grep -v "^mac/$n\.component/" >/dev/null; then
    echo "error: $out has entries outside mac/$n.component/" >&2
    exit 1
  fi
  echo "==> Packaged dist/$n.fb2k-component ($(du -h "$out" | cut -f1 | tr -d ' '))"
done
echo "==> build_all: all five built and packaged in dist/"
