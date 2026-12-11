#!/bin/sh
# Test of the release logic, without GitHub.
#
#   test/release/run.sh [work directory]
#
# scripts/release.sh runs in CI after every push to main and decides whether
# a release is due. Here it runs against repositories made on the spot and
# against fake_gh.py, a stand-in for the GitHub CLI that keeps the releases
# in a directory and can be told to fail at a chosen call. Nothing leaves
# this machine.
#
# Every case has a world of its own under the work directory:
#
#   origin.git   the repository "on GitHub": where the pushes go and where
#                publishing a release creates its tag
#   dev/         the developer's clone: the test commits and pushes from it
#   ci-N/        what CI has in its run N: a new clone of origin.git, with
#                the whole history and the tags, at the pushed commit.
#                scripts/release.sh runs there
#   gh/          the releases, as fake_gh.py keeps them
#
# The project in them has the scripts and the manifests of this repository,
# as they are in the working tree, a changelog that each case writes, and
# one small file in src/ and in examples/.
#
# The cases:
#
#    1. version 0.1.0, changelog Unreleased, no tags: check_version.sh
#       passes and nothing is published
#    2. the section of 0.1.0 gets a date: a draft, its two files, both
#       downloaded and compared, and then published. The tag appears last,
#       on that commit. The ZIP is the one scripts/package.sh gives in a
#       clean checkout of the tag, and the notes are compared whole
#    3. the same commit again: nothing
#    4. a new commit with the same version: nothing; and work on 0.2.0 with
#       its section Unreleased: nothing
#    5. 0.2.0 gets a date: its notes hold the section of 0.2.0 and no
#       other, and the commits after v0.1.0 and no other
#    6. a run fails after creating the draft and before uploading: the next
#       run publishes, and there is one release with its two files
#    7. the tag exists and the run fails before uploading the ZIP: the next
#       run uploads the ZIP and SHA256SUMS built from the tagged commit,
#       not from the latest one
#    8. the tag and the ZIP are published and SHA256SUMS is missing: the
#       next run uploads the checksum of the ZIP that is published
#    9. the tag is on a commit whose manifests have another version: fails
#   10. the version is below the latest tag: fails
#   11. library.json and library.properties differ: check_version.sh fails,
#       and release.sh with it, before it calls gh
#
#   12. a file that arrives damaged when it is uploaded: noticed before the
#       draft is published, and the next run publishes
#   13. what else release.sh refuses: a tag on a commit that is not in
#       main, a commit to release that is not in main, a clone without the
#       tags, a published release without its tag, a draft next to a
#       published release, a tag that turns up on another commit while the
#       release is published or that never turns up, an unknown option. And
#       a tag that takes a moment to turn up is waited for
#   14. --dry-run changes nothing
#   15. two pushes before CI gets to the first one
#   16. what check_version.sh accepts and refuses
#   17. what release_notes.sh refuses; notes written again later are the
#       same; and the lines of a paragraph of the changelog are joined in
#       the notes, with everything that is not running text left as it is
#   18. every call to gh made to fail in turn, once before it takes effect
#       and once after, in three situations: leftover drafts and no tag; a
#       tag and no release; a release without its files. No failure leaves
#       a tag without its complete release, and the run after it completes
#       the release
#   19. the files of this repository, with its own changelog: published,
#       and the ZIP is the one of a clean checkout
#   20. every command line that release.sh gave to gh, given to the real
#       gh with --help added: it must know every flag. Needs the GitHub CLI;
#       without it this case is announced as NOT EXECUTED, and with
#       MLKEM_REQUIRE_GH=1, as in CI, that is a failure
#
# Needs git, zip, tar, sha256sum, timeout, python3, GNU sed and the usual
# POSIX tools. PYTHON chooses the Python, and MLKEM_REAL_GH the real gh.
#
# SPDX-License-Identifier: Apache-2.0

set -eu

LC_ALL=C
export LC_ALL

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
python=${PYTHON:-python3}

if [ $# -gt 1 ]; then
  echo "usage: $0 [work directory]" >&2
  exit 2
fi
if [ $# -eq 1 ]; then
  mkdir -p "$1"
  work=$(cd "$1" && pwd)
  # Only what this script made there in an earlier run.
  rm -rf "$work/template" "$work/project" "$work/worlds" "$work/gh" "$work/gh-config"
else
  work=$(mktemp -d)
  trap 'rm -rf "$work"' EXIT
fi

for tool in git zip tar sha256sum "$python"; do
  command -v "$tool" > /dev/null || {
    echo "FAILED: release test: $tool is needed" >&2
    exit 1
  }
done

# Git as it is out of the box, whoever runs this and wherever: no
# configuration of the user or of the system, a fixed author, and dates
# that the test sets.
GIT_CONFIG_GLOBAL=/dev/null
GIT_CONFIG_SYSTEM=/dev/null
GIT_CONFIG_NOSYSTEM=1
GIT_AUTHOR_NAME="Release Test"
GIT_AUTHOR_EMAIL="release-test@example.invalid"
GIT_COMMITTER_NAME=$GIT_AUTHOR_NAME
GIT_COMMITTER_EMAIL=$GIT_AUTHOR_EMAIL
export GIT_CONFIG_GLOBAL GIT_CONFIG_SYSTEM GIT_CONFIG_NOSYSTEM
export GIT_AUTHOR_NAME GIT_AUTHOR_EMAIL GIT_COMMITTER_NAME GIT_COMMITTER_EMAIL
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE GIT_CEILING_DIRECTORIES
# What CI sets and release.sh, package.sh or gh would read.
unset GH GH_TOKEN GH_REPO GITHUB_TOKEN GITHUB_STEP_SUMMARY SOURCE_DATE_EPOCH
unset MLKEM_RELEASE_REMOTE MLKEM_RELEASE_BRANCH
unset FAKE_GH_FAIL FAKE_GH_DAMAGE FAKE_GH_TAG_ELSEWHERE FAKE_GH_TAG_LATE
unset MLKEM_RELEASE_TAG_WAIT

# The stand-in, as a command called gh.
FAKE_GH_PYTHON=$python
FAKE_GH_SCRIPT=$here/fake_gh.py
export FAKE_GH_PYTHON FAKE_GH_SCRIPT
# shellcheck disable=SC2016  # for the shell that runs the file to expand
printf '%s\n' '#!/bin/sh' 'exec "$FAKE_GH_PYTHON" -B "$FAKE_GH_SCRIPT" "$@"' > "$work/gh"
chmod +x "$work/gh"
gh() { "$work/gh" "$@"; }

cases=0
checks=0
title=""
world=""
begin() { title=$1; }
end() {
  echo "ok  $title"
  cases=$((cases + 1))
}
ok() { checks=$((checks + 1)); }
fail() {
  echo "FAILED: release test, case $title: $1" >&2
  if [ -n "$world" ] && [ -s "$world/out" ]; then
    echo "  the last run printed:" >&2
    sed 's/^/    | /' "$world/out" >&2
  fi
  exit 1
}

url=$(sed -n 's/^url=//p' "$root/library.properties")
upstream_ref=$(sed -n 's/^# ref: //p' "$root/upstream/UPSTREAM.sha256")
upstream_commit=$(sed -n 's/^# commit: //p' "$root/upstream/UPSTREAM.sha256")
[ -n "$url" ] && [ -n "$upstream_ref" ] && [ -n "$upstream_commit" ] || {
  echo "FAILED: release test: library.properties has no url, or UPSTREAM.sha256 no ref and commit" >&2
  exit 1
}

############################## The worlds ##################################

# The files of this repository that a commit made now would hold, under the
# paths given: as scripts/package.sh takes them.
copy_project() {          # <directory> <path>...
  target=$1
  shift
  mkdir -p "$target"
  if git -C "$root" rev-parse --is-inside-work-tree > /dev/null 2>&1; then
    (cd "$root" && git ls-files --cached --others --exclude-standard -- "$@") | sort -u > "$work/listed"
    (cd "$root" && git ls-files --deleted -- "$@") | sort -u > "$work/deleted"
    comm -23 "$work/listed" "$work/deleted" > "$work/files"
  else
    (cd "$root" && find "$@" -type f) | sort > "$work/files"
  fi
  (cd "$root" && tar -cf - --files-from="$work/files") | tar -xf - -C "$target"
}

set_version() {           # <version>: in both manifests of $dev
  sed -i "s/^version=.*/version=$1/" "$dev/library.properties"
  sed -i "s/^\\( *\"version\": *\"\\)[^\"]*/\\1$1/" "$dev/library.json"
}

changelog() {             # <title>=<text>...: the changelog of $dev, with those sections
  {
    echo "# Changelog"
    echo
    for section in "$@"; do
      echo "## ${section%%=*}"
      echo
      echo "### Added"
      echo
      echo "- ${section#*=}"
      echo
    done
  } > "$dev/CHANGELOG.md"
}

commit() {                # <subject>: everything in $dev; the commit is left in $last
  clock=$((clock + 60))
  git -C "$dev" add -A
  GIT_AUTHOR_DATE="@$clock +0000" GIT_COMMITTER_DATE="@$clock +0000" \
    git -C "$dev" commit -q -m "$1"
  last=$(git -C "$dev" rev-parse HEAD)
}

push() { git -C "$dev" push -q origin "${1:-main}"; }

# A tag made by hand and pushed, as a person would.
hand_tag() {              # <tag> <commit> [annotated]
  if [ "${3:-}" = annotated ]; then
    GIT_COMMITTER_DATE="@$clock +0000" git -C "$dev" tag -a -m "Version ${1#v}" "$1" "$2"
  else
    git -C "$dev" tag "$1" "$2"
  fi
  git -C "$dev" push -q origin "refs/tags/$1"
}

# The world every case starts from: version 0.1.0, its section of the
# changelog Unreleased, one commit, pushed.
template=$work/template
dev=$template/dev
clock=1767225600          # 2026-01-01 00:00:00 UTC
git init -q --bare -b main "$template/origin.git"
git init -q -b main "$dev"
git -C "$dev" remote add origin "$template/origin.git"
copy_project "$dev" scripts/check_version.sh scripts/package.sh scripts/release.sh \
  scripts/release_notes.sh library.properties library.json keywords.txt \
  README.md LICENSE upstream/UPSTREAM.md upstream/UPSTREAM.sha256
mkdir -p "$dev/src" "$dev/examples/hello"
echo "/* The library. */" > "$dev/src/mlkem.h"
echo "void setup() {} void loop() {}" > "$dev/examples/hello/hello.ino"
set_version 0.1.0
changelog "Unreleased=First version."
commit "Initial commit"
push
template_clock=$clock

# The names of a world, and a run of CI that has nothing special.
enter_world() {           # <name>
  world=$work/worlds/$1
  origin=$world/origin.git
  dev=$world/dev
  FAKE_GH_STATE=$world/gh
  FAKE_GH_ORIGIN=$origin
  export FAKE_GH_STATE FAKE_GH_ORIGIN
  clock=$template_clock
  runs=0
  fail_at=""
  damage=""
  options=""
  clone_options=""
  summary=""
}

new_world() {             # <name>
  enter_world "$1"
  mkdir -p "$work/worlds"
  cp -R "$template" "$world"
  mkdir "$FAKE_GH_STATE"
  git -C "$dev" remote set-url origin "$origin"
  c1=$(git -C "$dev" rev-parse HEAD)
}

# 0.1.0 with a date, committed and pushed; the commit is left in $c2.
date_first_version() {
  changelog "0.1.0 - 2026-01-15=First version."
  commit "Release 0.1.0"
  push
  c2=$last
}

# What CI does for a push: a new clone, at the commit, and release.sh in it.
# The exit status is left in $status and what it printed in $world/out.
#
#   fail_at        FAKE_GH_FAIL for this run
#   damage         FAKE_GH_DAMAGE for this run
#   options        options for release.sh
#   clone_options  options for git clone
#   summary        a file to be GITHUB_STEP_SUMMARY
ci() {                    # [commit]     default: main as origin has it
  runs=$((runs + 1))
  # shellcheck disable=SC2086
  git clone -q $clone_options "$origin" "$world/ci-$runs"
  git -C "$world/ci-$runs" checkout -q --detach "${1:-origin/main}"
  rm -f "$FAKE_GH_STATE/log" "$FAKE_GH_STATE/calls"
  status=0
  # A run takes a second or two. One that never ends (waiting for ever for a
  # tag that does not come, say) is ended here, and its status, 124, is not
  # one that any case expects.
  # shellcheck disable=SC2086
  FAKE_GH_FAIL=$fail_at FAKE_GH_DAMAGE=$damage GH="$work/gh" GITHUB_STEP_SUMMARY=$summary \
    timeout 120 "$world/ci-$runs/scripts/release.sh" $options > "$world/out" 2>&1 || status=$?
  fail_at=""
  damage=""
  options=""
  clone_options=""
  summary=""
}

############################ What is expected ##############################

expect_status() {         # <status>
  [ "$status" -eq "$1" ] || fail "release.sh ended with status $status, and $1 was expected"
  ok
}

expect_output() {         # <text>: a line of the last run has it
  grep -q -F -e "$1" "$world/out" || fail "release.sh did not say: $1"
  ok
}

same() {                  # <what> <expected file> <actual file>
  cmp -s "$2" "$3" || {
    echo "  expected:" >&2
    sed 's/^/    | /' "$2" >&2
    echo "  found:" >&2
    sed 's/^/    | /' "$3" >&2
    fail "$1"
  }
  ok
}

lines() {                 # <file> <line>...
  target=$1
  shift
  : > "$target"
  for line in "$@"; do
    echo "$line" >> "$target"
  done
}

# The releases, oldest first: "<tag> <draft|published> <target> <files>".
expect_releases() {       # <line>...
  lines "$world/expected" "$@"
  gh --state > "$world/actual"
  same "the releases are not the expected ones" "$world/expected" "$world/actual"
}

# The calls to gh of the last run: "<command> <tag|no-tag|-> <result>",
# where the second word tells whether the tag existed when the call came.
expect_calls() {          # <line>...
  lines "$world/expected" "$@"
  [ -f "$FAKE_GH_STATE/log" ] || : > "$FAKE_GH_STATE/log"   # no call at all
  same "the calls to gh are not the expected ones" "$world/expected" "$FAKE_GH_STATE/log"
}

tag_commit() {            # <tag>: the commit it is on in origin, or nothing
  git -C "$origin" rev-parse -q --verify "refs/tags/$1^{commit}" 2> /dev/null || true
}

expect_tags() {           # <tag>...: the tags of origin, exactly
  [ "$(git -C "$origin" tag --list | tr '\n' ' ')" = "$(printf '%s ' "$@" | sed 's/^ $//')" ] ||
    fail "the tags of origin are '$(git -C "$origin" tag --list | tr '\n' ' ')', and '$*' was expected"
  ok
}

# Everything a run could change.
snapshot() {              # <file>
  {
    gh --state
    if [ -d "$FAKE_GH_STATE/releases" ]; then
      (cd "$FAKE_GH_STATE" && find releases -type f | sort | xargs sha256sum)
    fi
    git -C "$origin" for-each-ref
  } > "$1"
}
before() { snapshot "$world/before"; }
expect_unchanged() {
  snapshot "$world/after"
  same "the run changed something" "$world/before" "$world/after"
}

release_dir() {           # <tag>: where the stand-in keeps its published release, or nothing
  for candidate in "$FAKE_GH_STATE"/releases/*; do
    [ -f "$candidate/tag" ] || continue
    if [ "$(cat "$candidate/tag")" = "$1" ] && [ "$(cat "$candidate/draft")" = false ]; then
      echo "$candidate"
      return 0
    fi
  done
}

# The ZIP and SHA256SUMS that scripts/package.sh gives in a clean checkout.
clean_package() {         # <commit> <directory>
  rm -rf "$world/checkout" "$2"
  git clone -q "$origin" "$world/checkout"
  git -C "$world/checkout" checkout -q --detach "$1"
  "$world/checkout/scripts/package.sh" "$2" > /dev/null
}

# The release of a version is all there, made from a commit: published once,
# without drafts next to it, its tag on the commit, its two files, and they
# are the ones of a clean checkout of the commit.
expect_complete() {       # <version> <commit>
  release=$(release_dir "v$1")
  [ -n "$release" ] || fail "there is no published release v$1"
  [ "$(gh --state | grep -c "^v$1 ")" -eq 1 ] ||
    fail "there is more than one release named v$1"
  [ "$(tag_commit "v$1")" = "$2" ] ||
    fail "the tag v$1 is on '$(tag_commit "v$1")', and $2 was expected"
  [ "$(cd "$release/assets" && echo *)" = "SHA256SUMS mlkem-esp32-$1.zip" ] ||
    fail "the files of v$1 are '$(cd "$release/assets" && echo *)'"
  clean_package "$2" "$world/clean"
  cmp -s "$world/clean/mlkem-esp32-$1.zip" "$release/assets/mlkem-esp32-$1.zip" ||
    fail "the ZIP of v$1 is not the one scripts/package.sh gives in a clean checkout of $2"
  cmp -s "$world/clean/SHA256SUMS" "$release/assets/SHA256SUMS" ||
    fail "the SHA256SUMS of v$1 is not the one of a clean checkout of $2"
  (cd "$release/assets" && sha256sum -c --status SHA256SUMS) ||
    fail "the SHA256SUMS of v$1 is not the checksum of its ZIP"
  [ "$(cat "$release/title")" = "mlkem-esp32 $1" ] ||
    fail "the title of v$1 is '$(cat "$release/title")'"
  ok
}

short() { git -C "$dev" rev-parse --short=12 "$1"; }

# The notes of a version, whole. The list of commits comes on standard
# input and the fence of its code block is an argument.
expect_notes() {          # <version> <text of its section> <line about the previous release> <fence>
  {
    printf '### Added\n\n- %s\n\n## Commits\n\n%s\n\n%s\n' "$2" "$3" "$4"
    cat
    printf '%s\n\n## mlkem-native\n\n' "$4"
    echo "The cryptographic code is [mlkem-native](https://github.com/pq-code-package/mlkem-native) $upstream_ref, commit [\`$upstream_commit\`](https://github.com/pq-code-package/mlkem-native/commit/$upstream_commit), vendored without modification."
  } > "$world/expected"
  same "the notes of v$1 are not the expected ones" "$world/expected" "$(release_dir "v$1")/notes"
}

############################### The cases ##################################

begin " 1. 0.1.0, Unreleased, no tags: nothing is published"
new_world first
[ "$("$dev/scripts/check_version.sh")" = "0.1.0 unreleased" ] ||
  fail "check_version.sh does not print '0.1.0 unreleased'"
ci
expect_status 0
expect_output "nothing to do: version 0.1.0 has no tag, and its section of the changelog is still Unreleased"
expect_calls "list - ok"
expect_releases
expect_tags
end

begin " 2. 0.1.0 gets a date: draft, two files, compared, published; the tag comes last"
date_first_version
[ "$("$dev/scripts/check_version.sh")" = "0.1.0 2026-01-15" ] ||
  fail "check_version.sh does not print '0.1.0 2026-01-15'"
summary=$world/summary
ci
expect_status 0
expect_output "release: published v0.1.0, on commit $c2, with mlkem-esp32-0.1.0.zip and SHA256SUMS"
grep -q -x -F -e "Release: published v0.1.0, on commit $c2, with mlkem-esp32-0.1.0.zip and SHA256SUMS" "$world/summary" ||
  fail "GITHUB_STEP_SUMMARY does not tell what was done"
# No call before the last one found the tag: it is publishing the draft that
# creates it.
expect_calls "list - ok" "create no-tag ok" "upload no-tag ok" \
  "download no-tag ok" "download no-tag ok" "edit no-tag ok"
expect_releases "v0.1.0 published $c2 SHA256SUMS,mlkem-esp32-0.1.0.zip"
expect_tags v0.1.0
expect_complete 0.1.0 "$c2"
expect_notes 0.1.0 "First version." "This is the first release: $url/commits/v0.1.0" '```' << EOF
$(short "$c2") Release 0.1.0
$(short "$c1") Initial commit
EOF
cp "$(release_dir v0.1.0)/notes" "$world/notes-0.1.0"
end

begin " 3. the same commit again: nothing"
before
ci
expect_status 0
expect_output "nothing to do: v0.1.0 is published with its two files"
expect_calls "list - ok" "view tag ok"
expect_unchanged
end

begin " 4. a new commit with the same version, then work on 0.2.0: nothing"
echo "A line more." >> "$dev/README.md"
commit "Fix a typo in the README"
push
c3=$last
before
ci
expect_status 0
expect_output "nothing to do: v0.1.0 is published with its two files"
expect_unchanged
expect_complete 0.1.0 "$c2"
set_version 0.2.0
changelog "Unreleased=Second version." "0.1.0 - 2026-01-15=First version."
commit "Start 0.2.0"
push
c4=$last
before
ci
expect_status 0
expect_output "nothing to do: version 0.2.0 has no tag, and its section of the changelog is still Unreleased"
expect_calls "list - ok"
expect_unchanged
end

begin " 5. 0.2.0 gets a date: notes with its section and the commits after v0.1.0, no other"
echo "/* More. */" >> "$dev/src/mlkem.h"
# Nothing in a subject may be taken as Markdown, not even the end of the
# code block the subjects are in.
# shellcheck disable=SC2016  # the backticks are part of the subject
commit 'Add `code`, **bold**, a ``` fence and @someone'
c5=$last
changelog "0.2.0 - 2026-02-20=Second version." "0.1.0 - 2026-01-15=First version."
commit "Release 0.2.0"
push
c6=$last
ci
expect_status 0
expect_calls "list - ok" "create no-tag ok" "upload no-tag ok" \
  "download no-tag ok" "download no-tag ok" "edit no-tag ok"
expect_releases "v0.1.0 published $c2 SHA256SUMS,mlkem-esp32-0.1.0.zip" \
  "v0.2.0 published $c6 SHA256SUMS,mlkem-esp32-0.2.0.zip"
expect_tags v0.1.0 v0.2.0
expect_complete 0.2.0 "$c6"
expect_complete 0.1.0 "$c2"
expect_notes 0.2.0 "Second version." \
  "Since [v0.1.0]($url/releases/tag/v0.1.0): $url/compare/v0.1.0...v0.2.0" '````' << EOF
$(short "$c6") Release 0.2.0
$(short "$c5") Add \`code\`, **bold**, a \`\`\` fence and @someone
$(short "$c4") Start 0.2.0
$(short "$c3") Fix a typo in the README
EOF
same "the notes of v0.1.0 changed" "$world/notes-0.1.0" "$(release_dir v0.1.0)/notes"
end

begin " 6. failure after creating the draft and before uploading: the next run publishes"
new_world draft
date_first_version
fail_at=3
ci
expect_status 1
expect_output "could not upload the files of v0.1.0"
expect_calls "list - ok" "create no-tag ok" "upload no-tag failed-before"
expect_releases "v0.1.0 draft $c2 -"
expect_tags
ci
expect_status 0
expect_output "deleting 1 draft(s) of v0.1.0 left by an earlier run"
expect_calls "list - ok" "delete no-tag ok" "create no-tag ok" "upload no-tag ok" \
  "download no-tag ok" "download no-tag ok" "edit no-tag ok"
expect_releases "v0.1.0 published $c2 SHA256SUMS,mlkem-esp32-0.1.0.zip"
expect_complete 0.1.0 "$c2"
end

begin " 7. tag without release, failure before uploading: completed from the tagged commit"
new_world tagged
date_first_version
hand_tag v0.1.0 "$c2" annotated
echo "/* Written after the tag. */" >> "$dev/src/mlkem.h"
commit "Work after the tag"
push
c3=$last
fail_at=3
ci
expect_status 1
expect_output "v0.1.0 exists and has no published release: creating it from the tagged commit"
expect_calls "list - ok" "create tag ok" "upload tag failed-before"
expect_releases "v0.1.0 draft $c2 -"
ci
expect_status 0
expect_releases "v0.1.0 published $c2 SHA256SUMS,mlkem-esp32-0.1.0.zip"
expect_complete 0.1.0 "$c2"
expect_notes 0.1.0 "First version." "This is the first release: $url/commits/v0.1.0" '```' << EOF
$(short "$c2") Release 0.1.0
$(short "$c1") Initial commit
EOF
# And not from the commit the run was on, which gives another ZIP.
clean_package "$c3" "$world/latest"
if cmp -s "$world/latest/mlkem-esp32-0.1.0.zip" "$(release_dir v0.1.0)/assets/mlkem-esp32-0.1.0.zip"; then
  fail "the ZIP of the latest commit is the same: this case would show nothing"
fi
ok
end

begin " 8. tag and ZIP published, SHA256SUMS missing: the checksum of the published ZIP"
new_world sums
date_first_version
ci
expect_status 0
release=$(release_dir v0.1.0)
rm "$release/assets/SHA256SUMS"
# A ZIP that is not the one this commit gives: what is published stays.
echo "a ZIP that somebody else built" > "$release/assets/mlkem-esp32-0.1.0.zip"
cp "$release/assets/mlkem-esp32-0.1.0.zip" "$world/published.zip"
ci
expect_status 0
expect_output "completed the release v0.1.0: ZIP was present: yes, SHA256SUMS was present: no"
expect_calls "list - ok" "view tag ok" "download tag ok" "upload tag ok" "download tag ok"
expect_releases "v0.1.0 published $c2 SHA256SUMS,mlkem-esp32-0.1.0.zip"
same "the published ZIP was replaced" "$world/published.zip" "$release/assets/mlkem-esp32-0.1.0.zip"
(cd "$release/assets" && sha256sum -c --status SHA256SUMS) ||
  fail "SHA256SUMS is not the checksum of the published ZIP"
ok
before
ci
expect_status 0
expect_output "nothing to do: v0.1.0 is published with its two files"
expect_unchanged
# The ZIP missing and SHA256SUMS there: the ZIP of the tagged commit is the
# one that checksum is of.
new_world zip
date_first_version
ci
rm "$(release_dir v0.1.0)/assets/mlkem-esp32-0.1.0.zip"
ci
expect_status 0
expect_output "completed the release v0.1.0: ZIP was present: no, SHA256SUMS was present: yes"
expect_complete 0.1.0 "$c2"
# The ZIP missing and a SHA256SUMS that is not the checksum of the ZIP of
# the tagged commit: nothing is uploaded, somebody must look at it.
release=$(release_dir v0.1.0)
rm "$release/assets/mlkem-esp32-0.1.0.zip"
echo "$(printf '%064d' 0)  mlkem-esp32-0.1.0.zip" > "$release/assets/SHA256SUMS"
before
ci
expect_status 1
expect_output "the SHA256SUMS of the release v0.1.0 is not the checksum of the ZIP of commit $c2"
expect_calls "list - ok" "view tag ok" "download tag ok"
expect_unchanged
end

begin " 9. the tag is on a commit with another version: fails"
new_world other
set_version 0.2.0
changelog "0.2.0 - 2026-02-20=Second version."
commit "Release 0.2.0"
push
hand_tag v0.2.0 "$c1"
before
ci
expect_status 1
expect_output "v0.2.0 points to $c1, whose manifests have version 0.1.0"
expect_calls "list - ok"
expect_unchanged
end

begin "10. the version is below the latest tag: fails"
new_world lower
date_first_version
ci
expect_status 0
set_version 0.0.9
changelog "0.0.9 - 2026-03-01=Going back."
commit "Release 0.0.9"
push
[ "$("$dev/scripts/check_version.sh")" = "0.0.9 2026-03-01" ] ||
  fail "check_version.sh does not print '0.0.9 2026-03-01'"
before
ci
expect_status 1
expect_output "the version is 0.0.9, below the latest tag, v0.1.0"
expect_calls "list - ok"
expect_unchanged
changelog "Unreleased=Going back."
commit "Not released yet"
push
before
ci
expect_status 1
expect_output "the version is 0.0.9, below the latest tag, v0.1.0"
expect_unchanged
# 0.10.0 is above 0.9.5, though it sorts below it as text.
new_world numbers
hand_tag v0.9.0 "$c1"
hand_tag v0.10.0 "$c1"
set_version 0.9.5
changelog "0.9.5 - 2026-03-01=Between the two."
commit "Release 0.9.5"
push
before
ci
expect_status 1
expect_output "the version is 0.9.5, below the latest tag, v0.10.0"
expect_unchanged
end

begin "11. library.json and library.properties differ: check_version.sh fails"
new_world manifests
date_first_version
sed -i 's/^\( *"version": *"\)[^"]*/\10.1.1/' "$dev/library.json"
commit "Change one manifest only"
push
if "$dev/scripts/check_version.sh" > "$world/out" 2>&1; then
  fail "check_version.sh passes"
fi
grep -q -F -e "check_version: library.properties has version '0.1.0' and library.json has '0.1.1'" "$world/out" ||
  fail "check_version.sh does not say which versions it found"
ok
before
ci
expect_status 1
expect_output "scripts/check_version.sh does not pass"
expect_calls
expect_unchanged
end

begin "12. a file damaged on its way up is noticed before publishing"
for name in mlkem-esp32-0.1.0.zip SHA256SUMS; do
  new_world "damaged-$name"
  date_first_version
  damage=$name
  ci
  expect_status 1
  case $name in
    SHA256SUMS) expect_output "the SHA256SUMS that was uploaded is not the one that was built" ;;
    *) expect_output "the ZIP that was uploaded is not the ZIP that was built" ;;
  esac
  expect_releases "v0.1.0 draft $c2 SHA256SUMS,mlkem-esp32-0.1.0.zip"
  expect_tags
  ci
  expect_status 0
  expect_releases "v0.1.0 published $c2 SHA256SUMS,mlkem-esp32-0.1.0.zip"
  expect_complete 0.1.0 "$c2"
done
end

begin "13. what else release.sh refuses"
# A tag on a commit that is not in main.
new_world side-tag
git -C "$dev" checkout -q -b side
echo "/* Not in main. */" >> "$dev/src/mlkem.h"
commit "Work on a side branch"
side=$last
hand_tag v0.1.0 "$side"
git -C "$dev" checkout -q main
date_first_version
before
ci
expect_status 1
expect_output "v0.1.0 points to $side, which is not in main"
expect_calls "list - ok"
expect_unchanged
# A commit to release that is not in main.
new_world side-commit
git -C "$dev" checkout -q -b side
changelog "0.1.0 - 2026-01-15=First version."
commit "Release 0.1.0 from a side branch"
push side
before
ci "$last"
expect_status 1
expect_output "the commit to release, $last, is not in main of origin"
expect_unchanged
# A clone without the tags: the notes would list the commits of every
# release.
new_world no-tags
date_first_version
ci
expect_status 0
before
clone_options=--no-tags
ci
expect_status 1
expect_output "this clone does not have the tag v0.1.0 of origin"
expect_unchanged
# A published release whose tag is gone.
git -C "$origin" update-ref -d refs/tags/v0.1.0
before
ci
expect_status 1
expect_output "a release v0.1.0 is published, but origin has no tag v0.1.0"
expect_calls "list - ok"
expect_unchanged
# A draft next to a published release is somebody's, and gh cannot tell
# the two apart by the name of the tag: nothing that names it is run.
new_world stray-draft
date_first_version
ci
expect_status 0
echo "Notes of a person." > "$world/person"
gh release create v0.1.0 --draft --target "$c1" --title "By hand" --notes-file "$world/person"
before
ci
expect_status 1
expect_output "1 draft(s) named v0.1.0 exist next to the published release: delete them by hand"
expect_calls "list - ok"
expect_unchanged
# The tag turns up on another commit while the release is being published.
new_world tag-race
date_first_version
FAKE_GH_TAG_ELSEWHERE=$c1
export FAKE_GH_TAG_ELSEWHERE
ci
unset FAKE_GH_TAG_ELSEWHERE
expect_status 1
expect_output "v0.1.0 was published, but the tag is on '$c1' and not on $c2"
# The tag takes a moment to show up after publishing: the script waits.
new_world tag-late
date_first_version
FAKE_GH_TAG_LATE=1
export FAKE_GH_TAG_LATE
ci
expect_status 0
expect_complete 0.1.0 "$c2"
# And it does not wait for ever.
new_world tag-never
date_first_version
FAKE_GH_TAG_LATE=never
MLKEM_RELEASE_TAG_WAIT=1
export MLKEM_RELEASE_TAG_WAIT
ci
unset FAKE_GH_TAG_LATE MLKEM_RELEASE_TAG_WAIT
expect_status 1
expect_output "v0.1.0 was published, but the tag is on 'no commit' and not on $c2"
# An option it does not have.
options=--publish
ci
expect_status 2
expect_calls
end

begin "14. --dry-run changes nothing"
new_world dry
date_first_version
before
options=--dry-run
ci
expect_status 0
expect_output "would publish v0.1.0 from commit $c2 (dry run: nothing was changed)"
expect_calls "list - ok"
expect_unchanged
ci
expect_status 0
rm "$(release_dir v0.1.0)/assets/SHA256SUMS"
before
options=--dry-run
ci
expect_status 0
expect_output "would complete the release v0.1.0: ZIP present: yes, SHA256SUMS present: no (dry run: nothing was changed)"
expect_calls "list - ok" "view tag ok"
expect_unchanged
end

begin "15. two pushes before CI gets to the first one"
new_world queue
date_first_version
echo "/* The second push. */" >> "$dev/src/mlkem.h"
commit "The second push"
push
ci "$c2"
expect_status 0
expect_output "published v0.1.0, on commit $c2"
expect_complete 0.1.0 "$c2"
before
ci
expect_status 0
expect_output "nothing to do: v0.1.0 is published with its two files"
expect_unchanged
end

begin "16. what check_version.sh accepts and refuses"
new_world versions
upstream=$upstream_ref
accepts() {               # <line it prints>
  [ "$("$dev/scripts/check_version.sh" 2> "$world/out")" = "$1" ] ||
    fail "check_version.sh does not print '$1'"
  ok
  git -C "$dev" reset -q --hard
}
refuses() {               # <what it says>
  if "$dev/scripts/check_version.sh" > "$world/out" 2>&1; then
    fail "check_version.sh passes, and it should say: $1"
  fi
  grep -q -F -e "check_version: $1" "$world/out" ||
    fail "check_version.sh does not say: $1"
  ok
  git -C "$dev" reset -q --hard
}
accepts "0.1.0 unreleased"
changelog "0.1.0 - 2026-12-20=First version."
accepts "0.1.0 2026-12-20"
set_version 10.20.30
changelog "10.20.30 - 2028-02-29=A leap day." "0.1.0 - 2026-12-20=First version."
accepts "10.20.30 2028-02-29"
# 0.10.0 is above 0.9.0: versions are compared as numbers, not as text.
set_version 0.10.0
changelog "Unreleased=Next." "0.9.0 - 2026-12-20=Ninth." "0.1.0 - 2026-01-15=First version."
accepts "0.10.0 unreleased"
for wrong in 0.1 0.1.0.1 01.1.0 0.1.00 0.1.0-rc1 v0.1.0; do
  set_version "$wrong"
  refuses "the version is '$wrong', which is not of the form X.Y.Z"
done
sed -i "s/^version=.*/version=0.1.1/" "$dev/library.properties"
refuses "library.properties has version '0.1.1' and library.json has '0.1.0'"
sed -i "/^version=/d" "$dev/library.properties"
refuses "library.properties has no version"
changelog "0.3.0 - 2026-12-20=Another."
refuses "the first section of the changelog is for version 0.3.0, and the manifests have 0.1.0"
changelog "0.1.0 - 2026-02-30=First version."
refuses "the changelog gives version 0.1.0 the date 2026-02-30, which does not exist"
changelog "0.1.0 - 2026-13-01=First version."
refuses "the changelog gives version 0.1.0 the date 2026-13-01, which does not exist"
changelog "0.1.0 (2026-12-20)=First version."
refuses "the first section of the changelog is '## 0.1.0 (2026-12-20)': it must be '## Unreleased' or '## 0.1.0 - YYYY-MM-DD'"
changelog "0.1.0=First version."
refuses "the first section of the changelog is '## 0.1.0': it must be"
changelog "0.1.0 - 2026-12-20=First version." "Unreleased=Later."
refuses "a section of the changelog is '## Unreleased', not '## X.Y.Z - YYYY-MM-DD'"
changelog "Unreleased=Next." "0.2.0 - 2026-12-20=Ahead."
refuses "the changelog has a section for version 0.2.0, above the 0.1.0 of the manifests"
set_version 0.3.0
changelog "0.3.0 - 2026-12-20=Third." "0.1.0 - 2026-01-15=First." "0.2.0 - 2026-06-01=Second."
refuses "the changelog has version 0.2.0 below version 0.1.0"
changelog "0.1.0 - 2026-12-20=First version." "0.1.0 - 2026-12-20=First version."
refuses "the changelog has version 0.1.0 below version 0.1.0"
echo "# Changelog" > "$dev/CHANGELOG.md"
refuses "the changelog has no sections"
rm "$dev/CHANGELOG.md"
refuses "$dev has no CHANGELOG.md"
sed -i 's/^# ref: .*/# ref: v9.9.9/' "$dev/upstream/UPSTREAM.sha256"
refuses "README.md names mlkem-native $upstream, and UPSTREAM.sha256 records v9.9.9"
sed -i '/^# ref: /d' "$dev/upstream/UPSTREAM.sha256"
refuses "UPSTREAM.sha256 does not record the release of mlkem-native"
for file in library.properties library.json README.md upstream/UPSTREAM.md; do
  grep -q -F -e "$upstream" "$dev/$file" || fail "$file does not name $upstream: the test cannot change it"
  sed -i "s/$upstream/v0.0.1/g" "$dev/$file"
  refuses "$file names mlkem-native v0.0.1, and UPSTREAM.sha256 records $upstream"
done
end

begin "17. what release_notes.sh refuses; notes written again are the same; wrapped lines are joined"
new_world notes
date_first_version
ci
expect_status 0
cp "$(release_dir v0.1.0)/notes" "$world/notes-0.1.0"
set_version 0.2.0
changelog "0.2.0 - 2026-02-20=Second version." "0.1.0 - 2026-01-15=First version."
commit "Release 0.2.0"
push
ci
expect_status 0
git clone -q "$origin" "$world/later"
"$world/later/scripts/release_notes.sh" 0.1.0 "$c2" > "$world/again"
same "the notes of 0.1.0, written again after 0.2.0, are not the ones published" "$world/notes-0.1.0" "$world/again"
"$world/later/scripts/release_notes.sh" 0.2.0 > "$world/again"
same "the notes of 0.2.0, written again, are not the ones published" "$(release_dir v0.2.0)/notes" "$world/again"
# The previous release is the one with the highest version below this one,
# as numbers: v0.10.0 and not v0.9.0.
set_version 0.11.0
changelog "0.11.0 - 2026-03-01=Eleventh." "0.2.0 - 2026-02-20=Second version." \
  "0.1.0 - 2026-01-15=First version."
commit "Release 0.11.0"
git -C "$dev" tag v0.9.0 "$c1"
git -C "$dev" tag v0.10.0 "$c2"
"$dev/scripts/release_notes.sh" 0.11.0 > "$world/again"
grep -q -x -F -e "Since [v0.10.0]($url/releases/tag/v0.10.0): $url/compare/v0.10.0...v0.11.0" "$world/again" ||
  fail "the notes of 0.11.0 do not take v0.10.0 as the previous release"
ok
# GitHub shows every line break of the notes of a release, and a changelog
# is wrapped at a fixed width: the lines of a paragraph and of an item of a
# list are joined into one. The rest is left as it is.
set_version 0.12.0
cat > "$dev/CHANGELOG.md" << 'EOF'
# Changelog

## 0.12.0 - 2026-03-02

A paragraph that the changelog
wraps at a fixed width, in
three lines.

### Added, with a title that is not joined
to this line.

- An item of a list that goes on
  in a second line, with `code`.
- A short one.
  - An item inside it, which also
    goes on.
1. A numbered item
   in two lines.
* A line that starts with a number, such as
  4.0.0, is not a numbered item, and
  -1 is not an item either.

A line that ends with two spaces  
keeps its break, and so does one with a backslash\
at its end.

```
code is   left
  as it is,

- with its lists
```

~~~
and so is this
~~~

| A table | is left |
| --- | --- |
| as it | is |

> A quote
> too.

    indented code
    as well

[a link]: https://example.invalid/defined
here

A paragraph before a rule
---
<details>
HTML
</details>
Last paragraph,
in two lines.

## 0.11.0 - 2026-03-01

### Added

- Eleventh.
EOF
commit "Release 0.12.0"
cat > "$world/expected" << 'EOF'
A paragraph that the changelog wraps at a fixed width, in three lines.

### Added, with a title that is not joined
to this line.

- An item of a list that goes on in a second line, with `code`.
- A short one.
  - An item inside it, which also goes on.
1. A numbered item in two lines.
* A line that starts with a number, such as 4.0.0, is not a numbered item, and -1 is not an item either.

A line that ends with two spaces  
keeps its break, and so does one with a backslash\
at its end.

```
code is   left
  as it is,

- with its lists
```

~~~
and so is this
~~~

| A table | is left |
| --- | --- |
| as it | is |

> A quote
> too.

    indented code
    as well

[a link]: https://example.invalid/defined
here

A paragraph before a rule
---
<details>
HTML
</details>
Last paragraph, in two lines.

EOF
"$dev/scripts/release_notes.sh" 0.12.0 | sed '/^## Commits$/,$d' > "$world/again"
same "the section of 0.12.0 in its notes is not the expected one" "$world/expected" "$world/again"
notes_refuses() {         # <what it says> <argument>...
  said=$1
  shift
  if "$world/later/scripts/release_notes.sh" "$@" > "$world/out" 2>&1; then
    fail "release_notes.sh $* passes"
  fi
  grep -q -F -e "$said" "$world/out" || fail "release_notes.sh $* does not say: $said"
  ok
}
notes_refuses "the changelog of the commit has no section '## 0.3.0 - <date>' with text" 0.3.0
notes_refuses "the changelog of the commit has no section '## 0.2.0 - <date>' with text" 0.2.0 "$c2"
notes_refuses "'two' is not a version of the form X.Y.Z" two
notes_refuses "there is no commit nowhere" 0.1.0 nowhere
notes_refuses "usage:"
end

begin "18. every call to gh failing in turn, before and after it takes effect"
# Each of these builds a situation and leaves in $release_commit the commit
# that the release must be made from.
leftover_drafts() {       # two drafts of earlier runs, one with a file; no tag
  date_first_version
  release_commit=$c2
  echo "Old notes." > "$world/old"
  gh release create v0.1.0 --draft --target "$c1" --title "Old" --notes-file "$world/old"
  gh release create v0.1.0 --draft --target "$c1" --title "Older" --notes-file "$world/old"
  gh release upload v0.1.0 "$world/old"
}
tag_alone() {             # the tag, made by hand, and main ahead of it
  date_first_version
  release_commit=$c2
  hand_tag v0.1.0 "$c2" annotated
  echo "/* Written after the tag. */" >> "$dev/src/mlkem.h"
  commit "Work after the tag"
  push
}
release_without_files() { # published, its two files gone, and main ahead
  date_first_version
  release_commit=$c2
  ci
  rm "$(release_dir v0.1.0)/assets/"*
  echo "/* Written after the tag. */" >> "$dev/src/mlkem.h"
  commit "Work after the tag"
  push
}
# What must hold after the run that failed.
no_tag_or_complete() {    # the tag is the last thing to appear
  if [ -n "$(tag_commit v0.1.0)" ]; then
    expect_complete 0.1.0 "$release_commit"
  fi
}
no_release_or_complete() { # nothing is published before it is complete
  [ "$(tag_commit v0.1.0)" = "$release_commit" ] || fail "the tag moved"
  if [ -n "$(release_dir v0.1.0)" ]; then
    expect_complete 0.1.0 "$release_commit"
  fi
}
release_stays() {
  [ "$(tag_commit v0.1.0)" = "$release_commit" ] || fail "the tag moved"
  [ -n "$(release_dir v0.1.0)" ] || fail "the release is gone"
}
# One failure: the situation, the run in which a call to gh fails, what must
# hold then, and the run after it.
one_failure() {           # <situation> <what must hold> <call number> <before|after>
  checks=0
  new_world "$1-$3-$4"
  "$1"
  if [ "$4" = after ]; then
    fail_at=$3:after
  else
    fail_at=$3
  fi
  ci
  [ "$status" -ne 0 ] ||
    fail "$1: call $3 to gh failed ($4 taking effect) and release.sh ended with status 0"
  grep -q "failed-$4\$" "$FAKE_GH_STATE/log" || fail "$1: call $3 to gh did not fail"
  ok
  "$2"
  ci
  [ "$status" -eq 0 ] ||
    fail "$1: the run after a failure of call $3 ($4 taking effect) did not pass"
  expect_complete 0.1.0 "$release_commit"
  echo "$checks" > "$world/checks"
}
# A run without failures tells how many calls there are. Then one world for
# each call and moment; they do not share anything, and run at once.
swept=0
sweep() {                 # <situation> <what must hold after a failure>
  new_world "$1"
  "$1"
  ci
  expect_status 0
  expect_complete 0.1.0 "$release_commit"
  total=$(cat "$FAKE_GH_STATE/calls")
  pids=""
  number=1
  while [ "$number" -le "$total" ]; do
    for moment in before after; do
      (one_failure "$1" "$2" "$number" "$moment") &
      pids="$pids $!"
    done
    number=$((number + 1))
  done
  failed=0
  for pid in $pids; do
    wait "$pid" || failed=1
  done
  [ "$failed" -eq 0 ] || exit 1
  number=1
  while [ "$number" -le "$total" ]; do
    for moment in before after; do
      checks=$((checks + $(cat "$work/worlds/$1-$number-$moment/checks")))
      swept=$((swept + 1))
    done
    number=$((number + 1))
  done
}
sweep leftover_drafts no_tag_or_complete
sweep tag_alone no_release_or_complete
sweep release_without_files release_stays
title="$title: $swept failures"
end

begin "19. the files of this repository, with its own changelog"
enter_world repository
mkdir -p "$FAKE_GH_STATE"
git init -q --bare -b main "$origin"
git init -q -b main "$dev"
git -C "$dev" remote add origin "$origin"
copy_project "$dev" scripts src examples library.properties library.json keywords.txt \
  README.md CHANGELOG.md LICENSE upstream/UPSTREAM.md upstream/UPSTREAM.sha256
version=$(sed -n 's/^version=//p' "$dev/library.properties")
# Its first section, with a date if it has none yet.
sed -i "0,/^## Unreleased\$/s//## $version - 2026-01-15/" "$dev/CHANGELOG.md"
commit "Everything"
push
state=$("$dev/scripts/check_version.sh") || fail "check_version.sh does not pass on this repository"
[ "${state%% *}" = "$version" ] && [ "${state#* }" != unreleased ] ||
  fail "check_version.sh prints '$state' for this repository with a dated changelog"
ci
expect_status 0
expect_output "published v$version, on commit $last"
expect_complete "$version" "$last"
# The notes start with the text of that section, and have every word of it,
# in order: only its line breaks change.
first=$(awk '/^## / { n++; next } n == 1 && NF { print; exit }' "$dev/CHANGELOG.md")
notes_first=$(sed -n 1p "$(release_dir "v$version")/notes")
[ -n "$first" ] && [ "${notes_first#"$first"}" != "$notes_first" ] ||
  fail "the notes do not start with the first line of the section: $first"
ok
words() { awk '{ for (i = 1; i <= NF; i++) print $i }'; }
awk '/^## / { n++; next } n == 1' "$dev/CHANGELOG.md" | words > "$world/words"
sed '/^## Commits$/,$d' "$(release_dir "v$version")/notes" | words > "$world/words-notes"
same "the notes do not have the words of the section" "$world/words" "$world/words-notes"
end

begin "20. the command lines, as the real GitHub CLI takes them"
real=${MLKEM_REAL_GH:-gh}
if command -v "$real" > /dev/null 2>&1; then
  mkdir -p "$work/gh-config"
  check_real() {
    GH_CONFIG_DIR="$work/gh-config" GH_NO_UPDATE_NOTIFIER=1 GH_PROMPT_DISABLED=1 \
      "$python" -B "$here/fake_gh.py" --check-real "$real" "$@" > "$work/real.log" 2>&1
  }
  world=""
  # First, that this way of asking does tell a flag gh does not have.
  echo '["release", "edit", "v0.1.0", "--publish"]' > "$work/wrong-call"
  if check_real "$work/wrong-call"; then
    fail "$real takes a flag that does not exist: this case would show nothing"
  fi
  check_real "$work"/worlds/*/gh/all-calls || {
    cat "$work/real.log" >&2
    fail "the real gh does not take what release.sh gives it"
  }
  title="$title: $(tail -n 1 "$work/real.log")"
  end
elif [ "${MLKEM_REQUIRE_GH:-0}" != 0 ]; then
  world=""
  fail "this case is required here (MLKEM_REQUIRE_GH) and cannot run: the GitHub CLI, $real, is not installed"
else
  echo "    $title"
  echo "    [NOT EXECUTED] the GitHub CLI is not installed here: the flags that release.sh"
  echo "                   gives to gh were checked against the stand-in only."
fi

echo "RELEASE TEST PASSED: $cases cases, $checks checks"
