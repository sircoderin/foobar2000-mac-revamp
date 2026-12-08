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
STAMP="$(date +%Y%m%d-%H%M%S)-$$"
SUMMARY=""
KEYCHAIN_FAILURES=""
BACKUPS=()        # "original|backup" pairs
COPIED_OLD=()     # old paths that were copied (for the cleanup command)
INSTALLED=()      # new component names whose install.sh was started
MOVED_COMPS=()    # old component names moved aside
FORK_DEST=""      # set only when the folder was created
STARTED=0         # set once the first change is about to happen

note() { SUMMARY="$SUMMARY
  $1"; }
sqlq() { printf '%s' "$1" | sed "s/'/''/g"; }

preflight() {
  if pgrep -x "$FOOBAR_PROCESS" >/dev/null 2>&1; then
    echo "ERROR: $FOOBAR_PROCESS is running. Quit it first." >&2; exit 1
  fi
  if [ "$SKIP_INSTALL" -eq 0 ] && [ "$FB2K_PROFILE" != "$HOME/Library/foobar2000-v2" ]; then
    echo "ERROR: FB2K_PROFILE is not the default; install.sh writes to the real profile. Use --skip-install." >&2; exit 1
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
  STARTED=1
  cp -p "$DB" "$DB.pre-rename-$STAMP"
  BACKUPS+=("$DB|$DB.pre-rename-$STAMP")
  note "backup: $DB.pre-rename-$STAMP"
  if [ -f "$LAYOUT" ]; then
    cp -p "$LAYOUT" "$LAYOUT.pre-rename-$STAMP"
    BACKUPS+=("$LAYOUT|$LAYOUT.pre-rename-$STAMP")
    note "backup: $LAYOUT.pre-rename-$STAMP"
  fi
}

# args (already SQL-escaped): old new where-condition. Rewrites exact values and "<old>/..." prefixes.
folder_rewrite_sql() {
  echo "UPDATE configStrings SET value=CASE WHEN value='$1' THEN '$2' ELSE replace(value,'$1/','$2/') END WHERE $3;"
}

migrate_settings() {
  local sql="" p o n t len
  for p in $PAIRS; do
    o="${p%%:*}"; n="${p##*:}"; len=$(( ${#o} + 1 ))
    for t in $TABLES; do
      sql="$sql INSERT OR IGNORE INTO $t(name,value) SELECT '$n.'||substr(name,$((len+1))), value FROM $t WHERE substr(name,1,$len)='$o.';"
    done
  done
  # Absolute paths inside copied string values: every pair, on rows of all five new prefixes
  local prof app cac cond="" q
  prof="$(sqlq "$FB2K_PROFILE")"; app="$(sqlq "$APP_SUPPORT")"; cac="$(sqlq "$CACHES")"
  for p in $PAIRS; do
    n="${p##*:}"; len=$(( ${#n} + 1 ))
    [ -n "$cond" ] && cond="$cond OR "
    cond="${cond}substr(name,1,$len)='$n.'"
  done
  for p in $PAIRS; do
    o="${p%%:*}"; n="${p##*:}"
    sql="$sql $(folder_rewrite_sql "$app/$o" "$app/$n" "$cond")"
    sql="$sql $(folder_rewrite_sql "$cac/$o" "$cac/$n" "$cond")"
  done
  sql="$sql $(folder_rewrite_sql "$prof/milkvanced-presets" "$prof/milkdrop-presets" "$cond")"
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
  rm -rf "$2.tmp.$$"
  ditto "$1" "$2.tmp.$$"
  mv "$2.tmp.$$" "$2"
  COPIED_OLD+=("$1")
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
  { set +x; } 2>/dev/null
  local old="$1" new="$2" acct="$3" val rc=0
  security find-generic-password -s "$new" -a "$acct" >/dev/null 2>&1 || rc=$?
  if [ "$rc" -eq 0 ]; then note "keychain: $new/$acct exists, skipped"; return 0; fi
  if [ "$rc" -ne 44 ]; then
    KEYCHAIN_FAILURES="$KEYCHAIN_FAILURES
  $new/$acct (could not check, exit $rc)"
    return 0
  fi
  rc=0
  val="$(security find-generic-password -s "$old" -a "$acct" -w 2>/dev/null)" || rc=$?
  if [ "$rc" -eq 44 ]; then note "keychain: $old/$acct not present, skipped"; return 0; fi
  if [ "$rc" -ne 0 ]; then
    KEYCHAIN_FAILURES="$KEYCHAIN_FAILURES
  $new/$acct (could not read old item, exit $rc)"
    val=""; return 0
  fi
  rc=0
  security add-generic-password -s "$new" -a "$acct" -w "$val" \
    -T /Applications/foobar2000.app -T /usr/bin/security >/dev/null 2>&1 || rc=$?
  val=""
  if [ "$rc" -eq 0 ]; then
    note "keychain: copied $old/$acct -> $new/$acct"
  else
    KEYCHAIN_FAILURES="$KEYCHAIN_FAILURES
  $new/$acct (could not write, exit $rc)"
  fi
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
  FORK_DEST=""
  for p in $PAIRS; do
    o="${p%%:*}"
    if [ -e "$uc/$o" ]; then
      mkdir -p "$dest"
      FORK_DEST="$dest"
      mv "$uc/$o" "$dest/"
      MOVED_COMPS+=("$o")
      moved=$((moved+1))
    fi
  done
  if [ "$moved" -gt 0 ]; then note "components: moved $moved old component(s) to $dest"
  else note "components: no old components found, nothing moved"; fi
  if [ "$SKIP_INSTALL" -eq 0 ]; then
    for p in $PAIRS; do
      n="${p##*:}"
      INSTALLED+=("$n")
      "$REPO_ROOT/components/$n/Scripts/install.sh"
    done
    note "components: installed new components"
  else
    note "components: install skipped (--skip-install)"
  fi
}

print_keychain_failures() {
  if [ -n "$KEYCHAIN_FAILURES" ]; then
    echo
    echo "Keychain items not copied, re-enter in Preferences:$KEYCHAIN_FAILURES"
  fi
}

print_recovery() { # undo commands for what has changed so far
  local b o
  echo "Backups:"
  for b in ${BACKUPS[@]+"${BACKUPS[@]}"}; do echo "  ${b#*|}"; done
  if [ -n "$FORK_DEST" ]; then
    echo "Old components were moved to: $FORK_DEST"
    echo "Undo (move them back):"
    for o in ${MOVED_COMPS[@]+"${MOVED_COMPS[@]}"}; do
      printf '  mv %q %q\n' "$FORK_DEST/$o" "$FB2K_PROFILE/user-components/$o"
    done
  fi
  if [ "${#INSTALLED[@]}" -gt 0 ]; then
    echo "Undo (remove the new components, so old and new never load together):"
    for o in "${INSTALLED[@]}"; do
      printf '  rm -rf %q\n' "$FB2K_PROFILE/user-components/$o"
    done
  fi
  echo "Undo (restore settings and layout). Valid only right after this run, before foobar2000 is started again:"
  echo "  (If this was a re-run, earlier *.pre-rename-* backups from previous runs also exist next to these.)"
  for b in ${BACKUPS[@]+"${BACKUPS[@]}"}; do
    printf '  cp -p %q %q\n' "${b#*|}" "${b%%|*}"
  done
}

on_exit() {
  local rc=$?
  if [ "$rc" -ne 0 ] && [ "$STARTED" -eq 1 ]; then
    echo >&2
    echo "MIGRATION FAILED (exit $rc) part-way. Done so far:" >&2
    echo "$SUMMARY" >&2
    print_keychain_failures >&2
    print_recovery >&2
  fi
}
trap on_exit EXIT

print_summary() {
  echo "Migration complete."
  echo "$SUMMARY"
  print_keychain_failures
  echo
  print_recovery
  echo
  if [ "${#COPIED_OLD[@]}" -gt 0 ] || [ -n "$FORK_DEST" ]; then
    echo "Old data was left in place. When satisfied, remove exactly what was copied with:"
    local c cmd="rm -rf"
    for c in ${COPIED_OLD[@]+"${COPIED_OLD[@]}"}; do cmd="$cmd $(printf '%q' "$c")"; done
    [ -n "$FORK_DEST" ] && cmd="$cmd $(printf '%q' "$FORK_DEST")"
    echo "  $cmd"
  else
    echo "Nothing was copied or moved on this run, so there is nothing new to clean up."
  fi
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
