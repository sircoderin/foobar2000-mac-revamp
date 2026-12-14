#!/bin/bash
#
# track_map.sh - Print the structure map the MilkDrop Visualizer builds for
# audio files, for tuning the analysis constants by ear.
#
# Decodes each file to mono 22050 Hz float with ffmpeg and runs it through
# track_map (Tools/track_map.cpp, built on demand into build/tools/ against
# src/Core/). Developer tool: not part of the Xcode project or the release.
#
# Usage: Tools/track_map.sh <file>...
#        Tools/track_map.sh --marks [marks-file]
# --marks compares the drops marked with M in the visualizer (default
# ~/Library/foobar2000-v2/milkdrop-drop-marks.tsv) with the detected drops: per
# track the marks, drops, hits (mark within one bar of a drop), misses and
# extra drops, then totals. Only subsong 0 of each marked track is analysed.
# Needs ffmpeg (brew install ffmpeg) and clang++.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
BIN="$PROJECT_DIR/build/tools/track_map"

if [ $# -eq 0 ]; then
    echo "Usage: $0 <file>... | --marks [marks-file]" >&2
    exit 1
fi
if ! command -v ffmpeg >/dev/null 2>&1; then
    echo "ERROR: ffmpeg not found (brew install ffmpeg)" >&2
    exit 1
fi

# Rebuild when the tool or any Core header is newer than the binary.
NEEDS_BUILD=0
if [ ! -x "$BIN" ] || [ "$SCRIPT_DIR/track_map.cpp" -nt "$BIN" ]; then
    NEEDS_BUILD=1
else
    for h in "$PROJECT_DIR"/src/Core/*.h; do
        if [ "$h" -nt "$BIN" ]; then NEEDS_BUILD=1; break; fi
    done
fi
if [ "$NEEDS_BUILD" -eq 1 ]; then
    mkdir -p "$(dirname "$BIN")"
    clang++ -O2 -std=c++17 -I "$PROJECT_DIR/src" "$SCRIPT_DIR/track_map.cpp" -o "$BIN"
fi

STATUS=0
if [ "$1" = "--marks" ]; then
    MARKS="${2:-$HOME/Library/foobar2000-v2/milkdrop-drop-marks.tsv}"
    if [ ! -f "$MARKS" ]; then
        echo "ERROR: marks file not found: $MARKS" >&2
        exit 1
    fi
    TOTALS="$(mktemp)"
    trap 'rm -f "$TOTALS"' EXIT
    PATHS="$("$BIN" --marks-paths "$MARKS")"
    while IFS= read -r f; do
        [ -z "$f" ] && continue
        if [ ! -f "$f" ]; then
            echo "== $f: not found" >&2
            STATUS=1
            continue
        fi
        ffmpeg -nostdin -v error -i "$f" -vn -ac 1 -ar 22050 -f f32le - | "$BIN" --marks "$MARKS" "$f" "$TOTALS" || STATUS=1
    done <<< "$PATHS"
    "$BIN" --marks-totals "$TOTALS"
    exit $STATUS
fi

for f in "$@"; do
    if [ ! -f "$f" ]; then
        echo "== $f: not found" >&2
        STATUS=1
        continue
    fi
    ffmpeg -nostdin -v error -i "$f" -vn -ac 1 -ar 22050 -f f32le - | "$BIN" "$(basename "$f")" || STATUS=1
done
exit $STATUS
