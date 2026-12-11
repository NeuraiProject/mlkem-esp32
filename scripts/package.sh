#!/bin/sh
# Build the ZIP of the library that a release publishes.
#
#   scripts/package.sh [output directory]      default: dist/
#
# Writes mlkem-esp32-<version>.zip, ready for "Add .ZIP Library" in the
# Arduino IDE, and SHA256SUMS next to it. The version is the one of
# library.properties, which must be the one of library.json.
#
# The ZIP holds what someone who uses the library needs and nothing else:
#
#   src/ examples/ library.properties library.json keywords.txt
#   README.md CHANGELOG.md LICENSE upstream/UPSTREAM.md upstream/UPSTREAM.sha256
#
# all inside one folder, mlkem-esp32/. Tests, scripts and work files are
# left out.
#
# Inside a git checkout, the files are the ones a commit made now would
# hold: tracked files and new files that git does not ignore, as they are in
# the working tree. Build output and other ignored files never get in. On a
# clean checkout that is exactly the commit. Outside git, every file under
# those paths is taken.
#
# The same files give the same ZIP, byte for byte: entries are sorted and
# carry one fixed time, SOURCE_DATE_EPOCH if it is set, otherwise the time
# of the last commit.
#
# Needs zip, sha256sum and GNU touch. test/package/run.sh builds the ZIP
# with this script and installs it.
#
# SPDX-License-Identifier: Apache-2.0

set -eu

# One collation order for sort and comm, whatever the user's locale.
LC_ALL=C
export LC_ALL

root=$(cd "$(dirname "$0")/.." && pwd)
out=${1:-$root/dist}
folder=mlkem-esp32
contents="src examples library.properties library.json keywords.txt README.md CHANGELOG.md LICENSE upstream/UPSTREAM.md upstream/UPSTREAM.sha256"

fail() {
  echo "FAILED: $1" >&2
  exit 1
}

command -v zip > /dev/null || fail "zip is needed"

version=$(sed -n 's/^version=//p' "$root/library.properties")
json_version=$(sed -n 's/^ *"version": *"\([^"]*\)".*/\1/p' "$root/library.json")
[ -n "$version" ] || fail "library.properties has no version"
[ "$version" = "$json_version" ] ||
  fail "library.properties has version $version and library.json has $json_version"
zip_name=$folder-$version.zip

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

cd "$root"
if git rev-parse --is-inside-work-tree > /dev/null 2>&1; then
  # Tracked files and untracked files that are not ignored, minus those
  # deleted from the working tree, which git still lists as tracked.
  # shellcheck disable=SC2086
  git ls-files --cached --others --exclude-standard -- $contents | sort -u > "$work/listed"
  # shellcheck disable=SC2086
  git ls-files --deleted -- $contents | sort -u > "$work/deleted"
  comm -23 "$work/listed" "$work/deleted" > "$work/files"
  epoch=${SOURCE_DATE_EPOCH:-$(git log -1 --format=%ct)}
else
  # shellcheck disable=SC2086
  find $contents -type f | sort > "$work/files"
  # The first moment a ZIP can record.
  epoch=${SOURCE_DATE_EPOCH:-315532800}
fi

for item in $contents; do
  grep -q -e "^$item\$" -e "^$item/" "$work/files" || fail "$item is missing"
done

mkdir "$work/$folder"
while IFS= read -r file; do
  mkdir -p "$work/$folder/$(dirname "$file")"
  cp "$file" "$work/$folder/$file"
  chmod 644 "$work/$folder/$file"
  echo "$folder/$file"
done < "$work/files" > "$work/entries"
find "$work/$folder" -exec touch -d "@$epoch" {} +

# -X: no extra fields (user, group, access times). -D: no entries for the
# folders. The times a ZIP stores are local times: UTC, so that the result
# does not depend on where it is built.
(cd "$work" && TZ=UTC zip -q -X -D "$zip_name" -@ < "$work/entries")

mkdir -p "$out"
out=$(cd "$out" && pwd)
mv "$work/$zip_name" "$out/$zip_name"
(cd "$out" && sha256sum "$zip_name" > SHA256SUMS)
echo "$out/$zip_name: $(wc -l < "$work/files") files, $(wc -c < "$out/$zip_name") bytes"
echo "sha256 $(cut -d' ' -f1 "$out/SHA256SUMS")"
