#!/bin/bash
# Test for Scripts/migrate_from_fork.sh. Runs only against a mktemp fixture.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
SCRIPT="$HERE/../migrate_from_fork.sh"

T="$(mktemp -d)"
mkdir -p "$T/home"
export HOME="$T/home"
FAKE_PID=""
trap '[ -n "$FAKE_PID" ] && kill "$FAKE_PID" 2>/dev/null; rm -rf "$T"' EXIT
export FB2K_PROFILE="$T/profile"
export APP_SUPPORT="$T/q'uote dir/Application Support"
export CACHES="$T/caches"
# Never match a real foobar2000 that may be running on the dev machine.
export FOOBAR_PROCESS="fb2k-migration-test-not-running"
# A stand-in for a running foobar2000: a tiny program under a unique name.
# macOS pgrep skips its own ancestors (launchd, this shell), so the stand-in
# must be a child of the test, not an ancestor of the script. It is compiled,
# because macOS kills copies of system binaries run from another folder.
RUNNING_PROC="fb2k-fake-run"  # under 16 chars: macOS truncates process names
printf '#include <unistd.h>\nint main(void){sleep(600);return 0;}\n' | cc -x c -o "$T/$RUNNING_PROC" - ||
  { echo "FAIL setup: cannot compile the stand-in process"; exit 1; }
"$T/$RUNNING_PROC" >/dev/null 2>&1 &
FAKE_PID=$!; disown "$FAKE_PID" 2>/dev/null || true
for _ in 1 2 3 4 5 6 7 8 9 10; do pgrep -x "$RUNNING_PROC" >/dev/null 2>&1 && break; sleep 0.2; done
pgrep -x "$RUNNING_PROC" >/dev/null 2>&1 || { echo "FAIL setup: stand-in process not visible to pgrep"; exit 1; }
DB="$FB2K_PROFILE/config.sqlite"
OLDS="shellvanced playvanced albumviewvanced milkvanced bandcamp"

mkdir -p "$FB2K_PROFILE/user-components" "$APP_SUPPORT" "$CACHES"
for t in "config INTEGER" "configStrings TEXT" "configInts INTEGER" "configBlobs BLOB" "configReals REAL"; do
  set -- $t
  sqlite3 "$DB" "CREATE TABLE $1 ( name TEXT UNIQUE PRIMARY KEY NOT NULL, value $2);"
done
APP_Q="$(printf '%s' "$APP_SUPPORT" | sed "s/'/''/g")"
sqlite3 "$DB" <<SQL
INSERT INTO configInts VALUES('foo_jl_shellvanced.sidebar_width',240);
INSERT INTO configStrings VALUES('foo_jl_playvanced.resume_state','state-abc');
INSERT INTO configStrings VALUES('foo_jl_milkvanced.last_preset','$FB2K_PROFILE/milkvanced-presets/a.milk');
INSERT INTO configStrings VALUES('foo_jl_bandcamp.wishlist_profile','x');
INSERT INTO configInts VALUES('foo_player_bar.spectrum_opacity',7);
INSERT INTO configInts VALUES('foo_jl_playvanced.spectrum_opacity',3);
INSERT INTO configStrings VALUES('foo_jl_playvanced.shell_dir','$APP_Q/foo_jl_shellvanced/f.txt');
INSERT INTO configStrings VALUES('foo_jl_milkvanced.preset_folder','$FB2K_PROFILE/milkvanced-presets');
INSERT INTO configStrings VALUES('foo_jl_queue_manager.saved_paths','q1');
SQL
printf 'splitter horizontal\n  ShellVanced\n playvanced\n  milkvanced opacity=50\n' > "$FB2K_PROFILE/UI-Layout.txt"
for n in $OLDS; do
  mkdir -p "$APP_SUPPORT/foo_jl_$n" "$CACHES/foo_jl_$n" "$FB2K_PROFILE/user-components/foo_jl_$n"
  echo "as-$n" > "$APP_SUPPORT/foo_jl_$n/f.txt"
  echo "ca-$n" > "$CACHES/foo_jl_$n/f.txt"
  echo "comp-$n" > "$FB2K_PROFILE/user-components/foo_jl_$n/c.txt"
done
mkdir -p "$FB2K_PROFILE/milkvanced-presets"
echo preset > "$FB2K_PROFILE/milkvanced-presets/a.milk"
echo shown > "$FB2K_PROFILE/milkvanced-shown.bin"

dump() { sqlite3 "$DB" ".dump"; }
q() { sqlite3 "$DB" "$1"; }
BEFORE_DUMP="$(dump)"
BEFORE_DUMP_FILE="$T/before.dump"; echo "$BEFORE_DUMP" > "$BEFORE_DUMP_FILE"
OLD_ROWS="$(sqlite3 "$DB" "SELECT 'a',name,value FROM configInts UNION ALL SELECT 's',name,value FROM configStrings WHERE name LIKE 'foo_jl_%' ORDER BY 1,2")"
OLD_TREE_SUM="$(cd "$T" && find "q'uote dir/Application Support"/foo_jl_* caches/foo_jl_* profile/milkvanced-presets profile/milkvanced-shown.bin -type f -print0 | sort -z | xargs -0 cat | shasum)"

FAILS=0
check() { # name, cmd...
  local n="$1"; shift
  if "$@"; then echo "PASS $n"; else echo "FAIL $n"; FAILS=$((FAILS+1)); fi
}

# refuses_while_running (runs first: must change nothing)
refuses_while_running_fn() {
  [ -f "$SCRIPT" ] || return 1
  local out; out="$(FOOBAR_PROCESS="$RUNNING_PROC" bash "$SCRIPT" --skip-keychain --skip-install 2>&1)"; local rc=$?
  [ $rc -ne 0 ] && printf "%s" "$out" | grep -qF "is running" && ! ls "$FB2K_PROFILE"/*.pre-rename-* >/dev/null 2>&1 && [ "$(dump)" = "$BEFORE_DUMP" ] && [ ! -d "$FB2K_PROFILE/user-components-disabled" ]
}
check refuses_while_running refuses_while_running_fn

profile_override_needs_skip_install() {
  [ -f "$SCRIPT" ] || return 1
  bash "$SCRIPT" --skip-keychain >/dev/null 2>&1 && return 1
  ! ls "$FB2K_PROFILE"/*.pre-rename-* >/dev/null 2>&1 && [ "$(dump)" = "$BEFORE_DUMP" ] && [ ! -d "$FB2K_PROFILE/user-components-disabled" ]
}
check profile_override_needs_skip_install profile_override_needs_skip_install

bash "$SCRIPT" --skip-keychain --skip-install > "$T/run.out" 2>&1
RUN_RC=$?
[ $RUN_RC -eq 0 ] || { echo "FAIL script exit $RUN_RC"; cat "$T/run.out"; FAILS=$((FAILS+1)); }

settings_copied() {
  [ "$(q "SELECT value FROM configInts WHERE name='foo_library_shell.sidebar_width'")" = 240 ] &&
  [ "$(q "SELECT value FROM configStrings WHERE name='foo_player_bar.resume_state'")" = state-abc ] &&
  [ "$(q "SELECT value FROM configStrings WHERE name='foo_bandcamp.wishlist_profile'")" = x ]
}
existing_new_key_kept() { [ "$(q "SELECT value FROM configInts WHERE name='foo_player_bar.spectrum_opacity'")" = 7 ]; }
preset_path_rewritten() {
  case "$(q "SELECT value FROM configStrings WHERE name='foo_vis_milkdrop.last_preset'")" in
    */milkdrop-presets/a.milk) return 0;; *) return 1;; esac
}
queue_manager_untouched() {
  [ -z "$(q "SELECT 1 FROM configStrings WHERE name='foo_player_bar.saved_paths'")" ] &&
  [ "$(q "SELECT value FROM configStrings WHERE name='foo_jl_queue_manager.saved_paths'")" = q1 ]
}
layout_names_rewritten_keep_indent_and_params() {
  local want; want="$(printf 'splitter horizontal\n  library_shell\n player_bar\n  milkdrop_visualizer opacity=50')"
  [ "$(cat "$FB2K_PROFILE/UI-Layout.txt")" = "$want" ]
}
folders_copied() {
  local pairs="shellvanced:foo_library_shell playvanced:foo_player_bar albumviewvanced:foo_album_grid milkvanced:foo_vis_milkdrop bandcamp:foo_bandcamp" p o n
  for p in $pairs; do o="${p%%:*}"; n="${p##*:}"
    [ "$(cat "$APP_SUPPORT/$n/f.txt")" = "as-$o" ] || return 1
    [ "$(cat "$CACHES/$n/f.txt")" = "ca-$o" ] || return 1
  done
  [ "$(cat "$FB2K_PROFILE/milkdrop-presets/a.milk")" = preset ] &&
  [ "$(cat "$FB2K_PROFILE/milkdrop-shown.bin")" = shown ]
}
cross_prefix_path_rewritten() {
  [ "$(q "SELECT value FROM configStrings WHERE name='foo_player_bar.shell_dir'")" = "$APP_SUPPORT/foo_library_shell/f.txt" ]
}
exact_folder_value_rewritten() {
  [ "$(q "SELECT value FROM configStrings WHERE name='foo_vis_milkdrop.preset_folder'")" = "$FB2K_PROFILE/milkdrop-presets" ]
}
old_data_untouched() {
  local rows; rows="$(sqlite3 "$DB" "SELECT 'a',name,value FROM configInts WHERE name LIKE 'foo_jl_%' UNION ALL SELECT 's',name,value FROM configStrings WHERE name LIKE 'foo_jl_%' ORDER BY 1,2")"
  # every original old row must still be present
  local line; while IFS= read -r line; do
    printf '%s\n' "$rows" | grep -qxF -- "$line" || return 1
  done <<< "$(printf '%s\n' "$OLD_ROWS" | grep 'foo_jl_')"
  local sum; sum="$(cd "$T" && find "q'uote dir/Application Support"/foo_jl_* caches/foo_jl_* profile/milkvanced-presets profile/milkvanced-shown.bin -type f -print0 | sort -z | xargs -0 cat | shasum)"
  # sum is over old paths; new paths are not included in the find list
  [ "$sum" = "$OLD_TREE_SUM" ]
}
backups_made() {
  ls "$FB2K_PROFILE"/config.sqlite.pre-rename-* >/dev/null 2>&1 &&
  ls "$FB2K_PROFILE"/UI-Layout.txt.pre-rename-* >/dev/null 2>&1
}
old_components_moved() {
  ls -d "$FB2K_PROFILE"/user-components/foo_jl_* >/dev/null 2>&1 && return 1
  local d n; d="$(ls -d "$FB2K_PROFILE"/user-components-disabled/fork-*/ | head -1)"
  for n in $OLDS; do [ -f "$d/foo_jl_$n/c.txt" ] || return 1; done
  return 0
}
rerun_keeps_newer_values() {
  sqlite3 "$DB" "UPDATE configInts SET value=300 WHERE name='foo_library_shell.sidebar_width'"
  bash "$SCRIPT" --skip-keychain --skip-install >/dev/null 2>&1 || return 1
  [ "$(q "SELECT value FROM configInts WHERE name='foo_library_shell.sidebar_width'")" = 300 ]
}

for f in settings_copied existing_new_key_kept preset_path_rewritten queue_manager_untouched \
  layout_names_rewritten_keep_indent_and_params folders_copied old_data_untouched backups_made \
  cross_prefix_path_rewritten exact_folder_value_rewritten old_components_moved rerun_keeps_newer_values; do
  check "$f" "$f"
done

[ $FAILS -eq 0 ] && { echo "ALL PASS"; exit 0; }
echo "$FAILS FAILED"; exit 1
