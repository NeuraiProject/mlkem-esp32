#!/bin/sh
# Check that the version of the library is the same wherever it is written.
#
#   scripts/check_version.sh [directory]     default: this repository
#
# It fails unless:
#
#   - library.properties and library.json carry the same version, and it has
#     the form X.Y.Z: three numbers, without leading zeros and with nothing
#     after them;
#   - the first section of CHANGELOG.md is "## Unreleased", or is
#     "## X.Y.Z - YYYY-MM-DD" for that version, with a date that exists.
#     The sections below it are versions with a date, each one lower than
#     the one above, and none of them above the version of the manifests;
#   - the release of mlkem-native that library.properties, library.json,
#     README.md and UPSTREAM.md name is the one recorded in UPSTREAM.sha256.
#
# On success it prints one line: the version, and "unreleased" or the date
# of its section of the changelog.
#
#   0.1.0 unreleased
#   0.1.0 2026-12-20
#
# scripts/release.sh reads that line to decide whether there is something to
# publish: a version is published when its section gets a date.
#
# Needs a POSIX shell, sed, awk, sort -V and GNU date.
#
# SPDX-License-Identifier: Apache-2.0

set -eu

LC_ALL=C
export LC_ALL

if [ $# -gt 1 ]; then
  echo "usage: $0 [directory]" >&2
  exit 2
fi
root=${1:-$(dirname "$0")/..}
root=$(cd "$root" && pwd)

problems=0
problem() {
  echo "check_version: $1" >&2
  problems=$((problems + 1))
}

# release.sh also checks tagged trees from before the directory move.
metadata=upstream/
if [ ! -d "$root/upstream" ] && [ -f "$root/UPSTREAM.sha256" ]; then
  metadata=""
fi
for file in library.properties library.json CHANGELOG.md "${metadata}UPSTREAM.sha256" README.md "${metadata}UPSTREAM.md"; do
  [ -f "$root/$file" ] || {
    echo "check_version: $root has no $file" >&2
    exit 1
  }
done

number='(0|[1-9][0-9]*)'
is_version() {
  printf '%s\n' "$1" | grep -q -E -x "$number\\.$number\\.$number"
}

# Succeeds if version $1 is lower than version $2.
lower() {
  [ "$1" != "$2" ] &&
    [ "$(printf '%s\n%s\n' "$1" "$2" | sort -V | head -n 1)" = "$1" ]
}

# --- The manifests ---

properties=$(sed -n 's/^version=//p' "$root/library.properties")
json=$(sed -n 's/^ *"version": *"\([^"]*\)".*/\1/p' "$root/library.json")
version=$properties
[ -n "$properties" ] || problem "library.properties has no version"
[ -n "$json" ] || problem "library.json has no version"
if [ "$properties" != "$json" ]; then
  problem "library.properties has version '$properties' and library.json has '$json'"
elif ! is_version "$version"; then
  problem "the version is '$version', which is not of the form X.Y.Z"
fi

# --- The changelog ---

# The titles of its sections, in order.
sections=$(mktemp)
trap 'rm -f "$sections"' EXIT
sed -n 's/^## //p' "$root/CHANGELOG.md" | sed 's/[[:space:]]*$//' > "$sections"

state=""
above=""
first=yes
while IFS= read -r title; do
  if [ "$first" = yes ] && [ "$title" = Unreleased ]; then
    state=unreleased
    first=no
    continue
  fi
  section=${title%% - *}
  date=${title#* - }
  if [ "$section - $date" != "$title" ] || ! is_version "$section" ||
    ! printf '%s\n' "$date" | grep -q -E -x '[0-9]{4}-[0-9]{2}-[0-9]{2}'; then
    if [ "$first" = yes ]; then
      problem "the first section of the changelog is '## $title': it must be '## Unreleased' or '## $version - YYYY-MM-DD'"
    else
      problem "a section of the changelog is '## $title', not '## X.Y.Z - YYYY-MM-DD'"
    fi
    first=no
    continue
  fi
  if [ "$(date -u -d "$date" +%Y-%m-%d 2> /dev/null)" != "$date" ]; then
    problem "the changelog gives version $section the date $date, which does not exist"
  fi
  if [ "$first" = yes ]; then
    if [ "$section" = "$version" ]; then
      state=$date
    else
      problem "the first section of the changelog is for version $section, and the manifests have $version"
    fi
  elif is_version "$version" && lower "$version" "$section"; then
    problem "the changelog has a section for version $section, above the $version of the manifests"
  fi
  if [ -n "$above" ] && ! lower "$section" "$above"; then
    problem "the changelog has version $section below version $above"
  fi
  above=$section
  first=no
done < "$sections"
[ "$first" = no ] || problem "the changelog has no sections"

# --- The release of mlkem-native ---

upstream=$(sed -n 's/^# ref: //p' "$root/${metadata}UPSTREAM.sha256")
[ -n "$upstream" ] || problem "UPSTREAM.sha256 does not record the release of mlkem-native"
# Where the documents name it: "mlkem-native v2.1.0", with or without the end
# of a link in between, and the table of UPSTREAM.md.
named() {                 # <file>
  {
    grep -o -E 'mlkem-native(\]\([^)]*\))? v[0-9][0-9.]*[0-9]' "$root/$1" | sed 's/.* //'
    # shellcheck disable=SC2016  # the backticks are text to match
    sed -n 's/^| Release | `\(.*\)` |$/\1/p' "$root/$1"
  } | sort -u
}
if printf '%s\n' "$upstream" | grep -q -E -x "v$number\\.$number\\.$number"; then
  for file in library.properties library.json README.md "${metadata}UPSTREAM.md"; do
    names=$(named "$file")
    [ -n "$names" ] || problem "$file does not name the release of mlkem-native"
    for name in $names; do
      [ "$name" = "$upstream" ] ||
        problem "$file names mlkem-native $name, and UPSTREAM.sha256 records $upstream"
    done
  done
fi

if [ "$problems" -ne 0 ]; then
  exit 1
fi
echo "$version $state"
