#!/bin/bash
# release_lib.sh - pure helpers for release.sh (no network, no git). Source it.

# _changelog_body FILE HEADING_PREFIX: body under the first line starting with
# the prefix, up to the next line starting with "## ", blank edges trimmed.
_changelog_body() {
  awk -v p="$2" '
    !f && index($0, p) == 1 { f = 1; next }
    f && /^## / { exit }
    f { lines[++n] = $0 }
    END {
      s = 1; while (s <= n && lines[s] ~ /^[ \t]*$/) s++
      e = n; while (e >= s && lines[e] ~ /^[ \t]*$/) e--
      for (i = s; i <= e; i++) print lines[i]
    }' "$1"
}

# changelog_section FILE VERSION: the body under "## [VERSION]" (whatever follows
# on the heading line), else under "## [Unreleased]". Returns 1 if both are empty.
changelog_section() {
  local file="$1" version="$2" body
  [ -f "$file" ] || return 1
  body="$(_changelog_body "$file" "## [$version]")"
  [ -n "$body" ] || body="$(_changelog_body "$file" "## [Unreleased]")"
  [ -n "$body" ] || return 1
  printf '%s\n' "$body"
}

# next_release_tag DATE_DOTTED EXISTING_TAG...: DATE if unused, else DATE.N with
# N one more than the highest same-day suffix (the bare DATE counts as 1).
next_release_tag() {
  local date="$1" t suffix max=0
  shift
  for t in "$@"; do
    if [ "$t" = "$date" ]; then
      [ "$max" -ge 1 ] || max=1
    else
      case "$t" in
        "$date".*)
          suffix="${t#"$date".}"
          case "$suffix" in
            ''|*[!0-9]*) ;;
            *) [ "$suffix" -gt "$max" ] && max="$suffix" ;;
          esac
          ;;
      esac
    fi
  done
  if [ "$max" -eq 0 ]; then echo "$date"; else echo "$date.$((max + 1))"; fi
}

# release_title DATE_DASHED "Name ver"...: "DATE: Name ver, Name ver".
release_title() {
  local date="$1" out="" item
  shift
  for item in "$@"; do
    if [ -z "$out" ]; then out="$item"; else out="$out, $item"; fi
  done
  echo "$date: $out"
}
