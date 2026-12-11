#!/bin/sh
# Write the notes of a release.
#
#   scripts/release_notes.sh <version> [commit]     default commit: HEAD
#
# Prints, in Markdown:
#
#   1. the section of that version in the CHANGELOG.md of the commit: the
#      changes, explained. The lines of each paragraph and of each item of
#      a list are joined into one, because GitHub shows every line break of
#      the notes of a release and the changelog is wrapped at a fixed width;
#   2. the commits since the previous release, newest first: those of the
#      commit that the tag of the previous version does not have. The
#      previous version is the highest one below <version> that has a tag
#      in the history of the commit. For the first release, all of them;
#   3. the link with which GitHub compares the two tags;
#   4. the release and the commit of mlkem-native that the library holds.
#
# Everything is read from the commit and from the tags, never from the
# working tree, so the notes of a version can be written again later and
# come out the same.
#
# The subjects of the commits go in a code block, as they are: nothing in
# them is taken as Markdown, as a link or as the mention of a user, and the
# fence of the block is longer than any row of backticks in them. Commits
# are named by the first twelve digits of their hash, whatever git would
# choose as the short form at the time.
#
# Needs git, awk, sed and sort -V.
#
# SPDX-License-Identifier: Apache-2.0

set -eu

LC_ALL=C
export LC_ALL

fail() {
  echo "release_notes: $1" >&2
  exit 1
}

if [ $# -lt 1 ] || [ $# -gt 2 ]; then
  echo "usage: $0 <version> [commit]" >&2
  exit 2
fi
version=$1
printf '%s\n' "$version" | grep -q -E -x '[0-9]+\.[0-9]+\.[0-9]+' ||
  fail "'$version' is not a version of the form X.Y.Z"

cd "$(dirname "$0")/.."
commit=$(git rev-parse --verify -q "${2:-HEAD}^{commit}") ||
  fail "there is no commit ${2:-HEAD}"

file() {                  # <path>: that file of the commit
  git show "$commit:$1" 2> /dev/null || fail "the commit has no $1"
}

# --- 1. The section of the changelog ---

# The lines of a paragraph, or of an item of a list, joined into one. What
# is not running text is left as it is: code blocks, tables, titles, quotes,
# rules, link definitions, HTML and lines indented as code. So is a line
# break that the text asks for, with two spaces or a backslash at the end
# of a line.
unwrap() {
  awk '
    function flush() {
      if (open) {
        print text
        open = 0
      }
    }
    {
      line = $0
      if (fence != "") {                      # inside a code block
        print line
        if ((fence == "`" && line ~ /^[ \t]*```+[ \t]*$/) ||
            (fence == "~" && line ~ /^[ \t]*~~~+[ \t]*$/)) {
          fence = ""
        }
        next
      }
      if (line ~ /^[ \t]*(```|~~~)/) {         # a code block begins
        flush()
        print line
        fence = (line ~ /^[ \t]*```/) ? "`" : "~"
        next
      }
      if (line ~ /^[ \t]*$/) {
        flush()
        print ""
        next
      }
      if (line ~ /^#/ || line ~ /^[ \t]*[|><]/ || line ~ /^[ \t]*\[[^]]*\]:/ ||
          line ~ /^[ \t]*(=+|-+|\*\*\*+|___+)[ \t]*$/ ||
          (!open && line ~ /^(    |\t)/)) {
        flush()
        print line
        next
      }
      if (line ~ /^[ \t]*([-*+]|[0-9]+[.)])[ \t]/) {
        flush()                               # an item of a list begins
      }
      if (open) {
        sub(/^[ \t]+/, "", line)
        text = text " " line
      } else {
        text = line
        open = 1
      }
      if (line ~ /(  |\\)$/) {
        flush()                               # a line break that was asked for
      }
    }
    END { flush() }'
}

# From the line after its title to the next title of the same level, without
# the empty lines at both ends.
section=$(file CHANGELOG.md | awk -v version="$version" '
  /^## / {
    inside = (index($0, "## " version " - ") == 1)
    next
  }
  inside {
    if ($0 ~ /^[ \t]*$/) { empty++; next }
    if (seen) { for (; empty > 0; empty--) print "" }
    empty = 0
    seen = 1
    print
  }' | unwrap)
[ -n "$section" ] ||
  fail "the changelog of the commit has no section '## $version - <date>' with text"

# --- 2. The commits since the previous release ---

previous=$(git tag --list 'v[0-9]*' --merged "$commit" | sed -n 's/^v\([0-9][0-9]*\.[0-9][0-9]*\.[0-9][0-9]*\)$/\1/p' |
  awk -v version="$version" '$0 != version' | {
    # The highest one that sorts below the version.
    while IFS= read -r candidate; do
      if [ "$(printf '%s\n%s\n' "$candidate" "$version" | sort -V | head -n 1)" = "$candidate" ]; then
        echo "$candidate"
      fi
    done
  } | sort -V | tail -n 1)

url=$(file library.properties | sed -n 's/^url=//p')
[ -n "$url" ] || fail "library.properties of the commit has no url"

if [ -n "$previous" ]; then
  range="v$previous..$commit"
  since="Since [v$previous]($url/releases/tag/v$previous): $url/compare/v$previous...v$version"
else
  range=$commit
  since="This is the first release: $url/commits/v$version"
fi
commits=$(git log --abbrev=12 --format='%h %s' "$range")
[ -n "$commits" ] || fail "there are no commits in $range"
# Three backticks, or one more than the longest row of them in the subjects.
fence=$(printf '%s\n' "$commits" | awk '
  {
    rest = $0
    while (match(rest, /`+/)) {
      if (RLENGTH > longest) longest = RLENGTH
      rest = substr(rest, RSTART + RLENGTH)
    }
  }
  END {
    for (n = (longest < 3) ? 3 : longest + 1; n > 0; n--) printf "`"
    print ""
  }')

# --- 4. mlkem-native ---

# Older tags kept the manifest at the repository root.
if git cat-file -e "$commit:upstream/UPSTREAM.sha256" 2> /dev/null; then
  manifest=$(file upstream/UPSTREAM.sha256)
else
  manifest=$(file UPSTREAM.sha256)
fi
upstream_ref=$(printf '%s\n' "$manifest" | sed -n 's/^# ref: //p')
upstream_commit=$(printf '%s\n' "$manifest" | sed -n 's/^# commit: //p')
[ -n "$upstream_ref" ] && [ -n "$upstream_commit" ] ||
  fail "UPSTREAM.sha256 of the commit does not record the release of mlkem-native"

cat << NOTES
$section

## Commits

$since

$fence
$commits
$fence

## mlkem-native

The cryptographic code is [mlkem-native](https://github.com/pq-code-package/mlkem-native) $upstream_ref, commit [\`$upstream_commit\`](https://github.com/pq-code-package/mlkem-native/commit/$upstream_commit), vendored without modification.
NOTES
