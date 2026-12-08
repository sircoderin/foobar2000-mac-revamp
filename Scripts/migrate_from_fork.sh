#!/bin/bash
# One-off migration from the fork's component names to the new ones.
# Copies settings, layout names, folders and Keychain items. Never deletes old data.
#
# Usage: Scripts/migrate_from_fork.sh [--skip-keychain] [--skip-install]
# Env overrides: FB2K_PROFILE, APP_SUPPORT, CACHES, FOOBAR_PROCESS
set -euo pipefail

FB2K_PROFILE="${FB2K_PROFILE:-$HOME/Library/foobar2000-v2}"
APP_SUPPORT="${APP_SUPPORT:-$HOME/Library/Application Support}"
CACHES="${CACHES:-$HOME/Library/Caches}"
FOOBAR_PROCESS="${FOOBAR_PROCESS:-foobar2000}"
REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"

SKIP_KEYCHAIN=0
SKIP_INSTALL=0
for arg in "$@"; do
  case "$arg" in
    --skip-keychain) SKIP_KEYCHAIN=1 ;;
    --skip-install) SKIP_INSTALL=1 ;;
    *) echo "Unknown option: $arg" >&2; exit 2 ;;
  esac
done

# old:new component file-name pairs
PAIRS="foo_jl_shellvanced:foo_library_shell
foo_jl_playvanced:foo_player_bar
foo_jl_albumviewvanced:foo_album_grid
foo_jl_milkvanced:foo_vis_milkdrop
foo_jl_bandcamp:foo_bandcamp"
TABLES="config configStrings configInts configReals configBlobs"

DB="$FB2K_PROFILE/config.sqlite"
LAYOUT="$FB2K_PROFILE/UI-Layout.txt"
STAMP="$(date +%Y%m%d-%H%M%S)"
SUMMARY=""
KEYCHAIN_FAILURES=""

note() { SUMMARY="$SUMMARY
  $1"; }
sqlq() { printf '%s' "$1" | sed "s/'/''/g"; }

preflight() {
  if pgrep -x "$FOOBAR_PROCESS" >/dev/null 2>&1; then
    echo "ERROR: $FOOBAR_PROCESS is running. Quit it first." >&2; exit 1
  fi
  command -v sqlite3 >/dev/null 2>&1 || { echo "ERROR: sqlite3 not found." >&2; exit 1; }
  [ -f "$DB" ] || { echo "ERROR: $DB not found." >&2; exit 1; }
  if [ "$SKIP_INSTALL" -eq 0 ]; then
    local p n
    for p in $PAIRS; do
      n="${p##*:}"
      [ -d "$REPO_ROOT/components/$n/build/Release/$n.component" ] || {
        echo "ERROR: missing build: components/$n/build/Release/$n.component" >&2; exit 1; }
    done
  fi
}

make_backups() {
  cp -p "$DB" "$DB.pre-rename-$STAMP"
  note "backup: $DB.pre-rename-$STAMP"
  if [ -f "$LAYOUT" ]; then
    cp -p "$LAYOUT" "$LAYOUT.pre-rename-$STAMP"
    note "backup: $LAYOUT.pre-rename-$STAMP"
  fi
}

migrate_settings() {
  local sql="" p o n t len
  for p in $PAIRS; do
    o="${p%%:*}"; n="${p##*:}"; len=$(( ${#o} + 1 ))
    for t in $TABLES; do
      sql="$sql INSERT OR IGNORE INTO $t(name,value) SELECT '$n.'||substr(name,$((len+1))), value FROM $t WHERE substr(name,1,$len)='$o.';"
    done
  done
  # Absolute paths inside copied string values
  local prof app cac
  prof="$(sqlq "$FB2K_PROFILE")"; app="$(sqlq "$APP_SUPPORT")"; cac="$(sqlq "$CACHES")"
  for p in $PAIRS; do
    o="${p%%:*}"; n="${p##*:}"; len=$(( ${#n} + 1 ))
    sql="$sql UPDATE configStrings SET value=replace(value,'$app/$o','$app/$n') WHERE substr(name,1,$len)='$n.';"
    sql="$sql UPDATE configStrings SET value=replace(value,'$cac/$o','$cac/$n') WHERE substr(name,1,$len)='$n.';"
    if [ "$n" = "foo_vis_milkdrop" ]; then
      sql="$sql UPDATE configStrings SET value=replace(value,'$prof/milkvanced-presets','$prof/milkdrop-presets') WHERE substr(name,1,$len)='$n.';"
    fi
  done
  sqlite3 "$DB" "BEGIN; $sql COMMIT;"
  note "settings: copied old-prefix rows to new prefixes (existing new rows kept)"
}

migrate_layout() {
  if [ ! -f "$LAYOUT" ]; then note "layout: no UI-Layout.txt, skipped"; return 0; fi
  local tmp="$LAYOUT.tmp.$$"
  sed -E \
    -e 's/^([ 	]*)(ShellVanced|shellvanced|vanced_shell)([ 	]|$)/\1library_shell\3/' \
    -e 's/^([ 	]*)(PlayVanced|playvanced|play_vanced|NowPlaying|nowplaying|now_playing|foo_jl_playvanced|jl_playvanced)([ 	]|$)/\1player_bar\3/' \
    -e 's/^([ 	]*)(AlbumViewVanced|albumviewvanced|album_view_vanced)([ 	]|$)/\1album_grid\3/' \
    -e 's/^([ 	]*)(MilkVanced|milkvanced|milk_vanced)([ 	]|$)/\1milkdrop_visualizer\3/' \
    "$LAYOUT" > "$tmp"
  cat "$tmp" > "$LAYOUT"
  rm -f "$tmp"
  note "layout: element names rewritten"
}

copy_dir() { # src dst
  if [ ! -e "$1" ]; then return 0; fi
  if [ -e "$2" ]; then note "folder: $2 exists, skipped"; return 0; fi
  ditto "$1" "$2"
  note "folder: copied $1 -> $2"
}

migrate_folders() {
  local p o n
  for p in $PAIRS; do
    o="${p%%:*}"; n="${p##*:}"
    copy_dir "$APP_SUPPORT/$o" "$APP_SUPPORT/$n"
    copy_dir "$CACHES/$o" "$CACHES/$n"
  done
  copy_dir "$FB2K_PROFILE/milkvanced-presets" "$FB2K_PROFILE/milkdrop-presets"
  copy_dir "$FB2K_PROFILE/milkvanced-shown.bin" "$FB2K_PROFILE/milkdrop-shown.bin"
}

kc_copy() { # old-service new-service account
  local old="$1" new="$2" acct="$3" val
  if security find-generic-password -s "$new" -a "$acct" >/dev/null 2>&1; then
    note "keychain: $new/$acct exists, skipped"; return 0
  fi
  if ! val="$(security find-generic-password -s "$old" -a "$acct" -w 2>/dev/null)"; then
    note "keychain: $old/$acct not found, skipped"; return 0
  fi
  if security add-generic-password -s "$new" -a "$acct" -w "$val" \
      -T /Applications/foobar2000.app -T /usr/bin/security >/dev/null 2>&1; then
    note "keychain: copied $old/$acct -> $new/$acct"
  else
    KEYCHAIN_FAILURES="$KEYCHAIN_FAILURES
  $new/$acct"
  fi
  val=""
}

migrate_keychain() {
  if [ "$SKIP_KEYCHAIN" -eq 1 ]; then note "keychain: skipped (--skip-keychain)"; return 0; fi
  kc_copy foo_jl_shellvanced.spotify foo_library_shell.spotify client_id
  kc_copy foo_jl_shellvanced.spotify foo_library_shell.spotify client_secret
  kc_copy foo_jl_bandcamp foo_bandcamp username
  kc_copy foo_jl_bandcamp foo_bandcamp password
}

migrate_components() {
  local uc="$FB2K_PROFILE/user-components" dest p o n moved=0
  dest="$FB2K_PROFILE/user-components-disabled/fork-$STAMP"
  for p in $PAIRS; do
    o="${p%%:*}"
    if [ -e "$uc/$o" ]; then
      mkdir -p "$dest"
      mv "$uc/$o" "$dest/"
      moved=$((moved+1))
    fi
  done
  note "components: moved $moved old component(s) to $dest"
  if [ "$SKIP_INSTALL" -eq 0 ]; then
    for p in $PAIRS; do
      n="${p##*:}"
      "$REPO_ROOT/components/$n/Scripts/install.sh"
    done
    note "components: installed new components"
  else
    note "components: install skipped (--skip-install)"
  fi
}

print_summary() {
  echo "Migration complete."
  echo "$SUMMARY"
  if [ -n "$KEYCHAIN_FAILURES" ]; then
    echo
    echo "Keychain items not copied, re-enter in Preferences:$KEYCHAIN_FAILURES"
  fi
  echo
  echo "Old data was left in place. When satisfied, remove it with:"
  echo "  rm -rf \"$APP_SUPPORT\"/foo_jl_* \"$CACHES\"/foo_jl_* \"$FB2K_PROFILE/milkvanced-presets\" \"$FB2K_PROFILE/milkvanced-shown.bin\" \"$FB2K_PROFILE/user-components-disabled/fork-$STAMP\""
}

main() {
  preflight
  make_backups
  migrate_settings
  migrate_layout
  migrate_folders
  migrate_keychain
  migrate_components
  print_summary
}

main
