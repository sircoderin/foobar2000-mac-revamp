#!/bin/bash
# components.sh - the five components and their names. Source it; do not run it.
#
#   COMPONENTS             file names, in release order
#   display_name <n>       e.g. "Library Shell"
#   version_macro <n>      e.g. LIBRARY_SHELL_VERSION
#   component_version <n>  the version string from shared/version.h

CI_REPO_ROOT="${CI_REPO_ROOT:-$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)}"

COMPONENTS=(foo_library_shell foo_player_bar foo_album_grid foo_vis_milkdrop foo_bandcamp)

display_name() {
  case "$1" in
    foo_library_shell) echo "Library Shell" ;;
    foo_player_bar) echo "Player Bar" ;;
    foo_album_grid) echo "Album Grid" ;;
    foo_vis_milkdrop) echo "MilkDrop Visualizer" ;;
    foo_bandcamp) echo "Bandcamp" ;;
    *) echo "unknown component: $1" >&2; return 1 ;;
  esac
}

version_macro() {
  case "$1" in
    foo_library_shell) echo "LIBRARY_SHELL_VERSION" ;;
    foo_player_bar) echo "PLAYER_BAR_VERSION" ;;
    foo_album_grid) echo "ALBUM_GRID_VERSION" ;;
    foo_vis_milkdrop) echo "MILKDROP_VISUALIZER_VERSION" ;;
    foo_bandcamp) echo "BANDCAMP_VERSION" ;;
    *) echo "unknown component: $1" >&2; return 1 ;;
  esac
}

component_version() {
  local macro v
  macro="$(version_macro "$1")" || return 1
  v="$(sed -n "s/^#define $macro \"\([^\"]*\)\".*/\1/p" "$CI_REPO_ROOT/shared/version.h" | head -1)"
  [ -n "$v" ] || { echo "no $macro in shared/version.h" >&2; return 1; }
  echo "$v"
}
