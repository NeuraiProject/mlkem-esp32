#!/bin/sh
# Publish the release of the version that library.properties names, if it is
# due.
#
#   scripts/release.sh [--dry-run]
#
# CI runs it after every push to main, once all the tests have passed, from
# a clone of the pushed commit with the whole history and the tags. A
# version X.Y.Z is released by giving its section of the changelog a date:
# while the first section is "## Unreleased", nothing is published.
#
# The script looks at what exists for the tag vX.Y.Z: the tag on the remote,
# the release on GitHub, its files. Then it takes the release to its
# complete state, or does nothing. It can be run again at any moment, also
# after a run that failed half way.
#
#   What it finds                                  What it does
#   ---------------------------------------------  --------------------------
#   No tag; the changelog says Unreleased          nothing
#   No tag; the changelog has "## X.Y.Z - <date>"  publishes the commit
#   No tag, and a draft left by an earlier run     deletes the draft, then
#                                                  publishes
#   Tag, and a release with its two files          nothing
#   Tag, and no release, or a draft, or a file     completes it, from the
#     missing                                      tagged commit
#   A published release and a draft of the same    fails: gh cannot tell
#     name                                         which of the two is meant
#   Tag on a commit whose manifests have another   fails
#     version, or that is not in main
#   No tag, and X.Y.Z is below the highest tag     fails
#
# To publish:
#
#   1. builds the ZIP and SHA256SUMS from the commit, with the
#      scripts/package.sh of that commit;
#   2. creates the release as a draft. A draft has no tag;
#   3. uploads the two files, downloads them again and compares;
#   4. publishes the draft. That is when GitHub creates the tag, on the
#      commit.
#
# So a failure at any point leaves no tag without its release.
#
# To complete a release that has its tag, everything comes from the tagged
# commit and not from the latest one: the ZIP is built from it, and the
# notes are those of that version. A file that is already published is not
# replaced: a missing SHA256SUMS is computed over the ZIP that is published,
# and a missing ZIP is uploaded only if it is the one that the published
# SHA256SUMS is the checksum of.
#
# The ZIP is the one that scripts/package.sh gives in a clean checkout of
# the tag, byte for byte, so anybody can build it again and compare.
#
# --dry-run tells what it would do and changes nothing.
#
# Needs git, the GitHub CLI (gh) with a token that can write releases
# (GH_TOKEN, and GH_REPO if the clone does not say which repository), zip,
# tar and sha256sum. GH names the gh command. MLKEM_RELEASE_REMOTE and
# MLKEM_RELEASE_BRANCH name the remote and the branch, origin and main by
# default. MLKEM_RELEASE_TAG_WAIT is how many seconds to wait for the tag to
# show up on the remote after publishing, 30 by default. A line that tells
# what was done goes to GITHUB_STEP_SUMMARY, if it is set.
#
# SPDX-License-Identifier: Apache-2.0

set -eu

LC_ALL=C
export LC_ALL

dry_run=no
case ${1:-} in
  "") ;;
  --dry-run) dry_run=yes ;;
  *)
    echo "usage: $0 [--dry-run]" >&2
    exit 2 ;;
esac

root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
gh=${GH:-gh}
remote=${MLKEM_RELEASE_REMOTE:-origin}
branch=${MLKEM_RELEASE_BRANCH:-main}
tag_wait=${MLKEM_RELEASE_TAG_WAIT:-30}

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

say() {
  echo "release: $1"
  if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then
    echo "Release: $1" >> "$GITHUB_STEP_SUMMARY"
  fi
}
fail() {
  echo "FAILED: release: $1" >&2
  if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then
    echo "Release failed: $1" >> "$GITHUB_STEP_SUMMARY"
  fi
  exit 1
}
done_nothing() {
  say "nothing to do: $1"
  exit 0
}

# --- What this commit says ---

state=$("$root/scripts/check_version.sh") || fail "scripts/check_version.sh does not pass"
version=${state%% *}
changelog=${state#* }
tag=v$version
zip_name=mlkem-esp32-$version.zip
head=$(git rev-parse --verify -q 'HEAD^{commit}') || fail "this is not a git repository with a commit"

# --- What exists ---

# The tags of the remote, each with the commit it points to, in $work/tags.
read_tags() {
  git ls-remote --tags "$remote" > "$work/ls-remote" ||
    fail "cannot read the tags of $remote"
  # An annotated tag has a second line, "<commit> refs/tags/<name>^{}".
  awk '{
    name = $2
    sub(/^refs\/tags\//, "", name)
    if (name ~ /\^\{\}$/) { sub(/\^\{\}$/, "", name); peeled[name] = $1 }
    else if (!(name in commit)) { commit[name] = $1; order[++n] = name }
  }
  END {
    for (i = 1; i <= n; i++) {
      name = order[i]
      print name, (name in peeled) ? peeled[name] : commit[name]
    }
  }' "$work/ls-remote" > "$work/tags"
}
read_tags

tag_commit() {            # <tag>: the commit it points to, or nothing
  awk -v tag="$1" '$1 == tag { print $2 }' "$work/tags"
}

# The version tags, lowest first.
sed -n 's/^v\([0-9][0-9]*\.[0-9][0-9]*\.[0-9][0-9]*\) .*/\1/p' "$work/tags" |
  sort -V > "$work/versions"
latest=$(tail -n 1 "$work/versions")

# The notes list the commits since the tag of the previous version, which
# they find among the tags of this clone: it must have the tags of the
# remote.
while read -r name commit; do
  case $name in
    v[0-9]*)
      [ "$(git rev-parse --verify -q "refs/tags/$name^{commit}" || true)" = "$commit" ] ||
        fail "this clone does not have the tag $name of $remote: it needs the whole history and the tags" ;;
  esac
done < "$work/tags"

# The branch as the remote has it now.
git fetch -q "$remote" "+refs/heads/$branch:refs/remotes/$remote/$branch" ||
  fail "cannot fetch $branch from $remote"

# The releases with this tag. A draft carries the name of the tag it will
# create, and there can be several drafts for one name.
"$gh" release list --limit 1000 --json tagName,isDraft \
  --jq '.[] | "\(.tagName) \(.isDraft)"' > "$work/releases" ||
  fail "cannot list the releases"
published=$(grep -c -x -F -e "$tag false" "$work/releases" || true)
drafts=$(grep -c -x -F -e "$tag true" "$work/releases" || true)

# --- The pieces ---

# Succeeds if version $1 is lower than version $2.
lower() {
  [ "$1" != "$2" ] &&
    [ "$(printf '%s\n%s\n' "$1" "$2" | sort -V | head -n 1)" = "$1" ]
}

# The files of a commit, in a directory of their own.
export_commit() {         # <commit> <directory>
  rm -rf "$2"
  mkdir -p "$2"
  git archive "$1" | tar -x -C "$2" || fail "cannot read the files of commit $1"
}

# Build the ZIP and SHA256SUMS of a commit in $work/dist, with the script of
# that commit and the date of that commit: what a clean checkout of it gives.
build() {                 # <commit>
  export_commit "$1" "$work/tree"
  [ -x "$work/tree/scripts/package.sh" ] || fail "commit $1 has no scripts/package.sh"
  rm -rf "$work/dist"
  # The files are not in a repository: git must not look for one above them.
  GIT_CEILING_DIRECTORIES="$work" \
    SOURCE_DATE_EPOCH=$(git log -1 --format=%ct "$1") \
    "$work/tree/scripts/package.sh" "$work/dist" > "$work/package.log" 2>&1 || {
    cat "$work/package.log" >&2
    fail "could not build the ZIP of commit $1"
  }
  [ -s "$work/dist/$zip_name" ] && [ -s "$work/dist/SHA256SUMS" ] ||
    fail "scripts/package.sh of commit $1 did not write $zip_name and SHA256SUMS"
}

# Download one file of the release and compare it with a local one.
published_is() {          # <file name> <local file>
  rm -rf "$work/back"
  mkdir "$work/back"
  "$gh" release download "$tag" --pattern "$1" --dir "$work/back" ||
    fail "cannot download $1 from the release"
  cmp -s "$work/back/$1" "$2"
}

delete_drafts() {
  [ "$drafts" -gt 0 ] || return 0
  say "deleting $drafts draft(s) of $tag left by an earlier run"
  left=$drafts
  while [ "$left" -gt 0 ]; do
    "$gh" release delete "$tag" --yes || fail "could not delete a draft of $tag"
    left=$((left - 1))
  done
}

# Draft, files, check, publish.
publish() {               # <commit>
  if [ "$dry_run" = yes ]; then
    say "would publish $tag from commit $1 (dry run: nothing was changed)"
    exit 0
  fi
  delete_drafts
  build "$1"
  "$root/scripts/release_notes.sh" "$version" "$1" > "$work/notes.md" ||
    fail "could not write the notes of $version"

  "$gh" release create "$tag" --draft --target "$1" \
    --title "mlkem-esp32 $version" --notes-file "$work/notes.md" ||
    fail "could not create the draft of $tag"
  "$gh" release upload "$tag" "$work/dist/$zip_name" "$work/dist/SHA256SUMS" ||
    fail "could not upload the files of $tag; the draft is left for the next run to replace"
  published_is "$zip_name" "$work/dist/$zip_name" ||
    fail "the ZIP that was uploaded is not the ZIP that was built"
  published_is SHA256SUMS "$work/dist/SHA256SUMS" ||
    fail "the SHA256SUMS that was uploaded is not the one that was built"

  "$gh" release edit "$tag" --draft=false || fail "could not publish the draft of $tag"

  # Publishing the draft creates the tag. If the remote does not show it at
  # once, look again for a while before calling it missing.
  waited=0
  while :; do
    read_tags
    created=$(tag_commit "$tag")
    if [ -n "$created" ] || [ "$waited" -ge "$tag_wait" ]; then
      break
    fi
    sleep 1
    waited=$((waited + 1))
  done
  [ "$created" = "$1" ] ||
    fail "$tag was published, but the tag is on '${created:-no commit}' and not on $1"
  say "published $tag, on commit $1, with $zip_name and SHA256SUMS"
}

# A published release that lacks a file.
complete_release() {              # <commit>
  "$gh" release view "$tag" --json assets --jq '.assets[].name' > "$work/assets" ||
    fail "cannot read the files of the release $tag"
  has_zip=no
  has_sums=no
  grep -q -x -F -e "$zip_name" "$work/assets" && has_zip=yes
  grep -q -x -F -e SHA256SUMS "$work/assets" && has_sums=yes
  if [ "$has_zip" = yes ] && [ "$has_sums" = yes ]; then
    done_nothing "$tag is published with its two files"
  fi
  if [ "$dry_run" = yes ]; then
    say "would complete the release $tag: ZIP present: $has_zip, SHA256SUMS present: $has_sums (dry run: nothing was changed)"
    exit 0
  fi

  if [ "$has_zip" = no ]; then
    build "$1"
    if [ "$has_sums" = yes ]; then
      # The checksum that is published is the checksum of some ZIP: it has
      # to be this one, or the release would get a ZIP that its own
      # SHA256SUMS does not match.
      published_is SHA256SUMS "$work/dist/SHA256SUMS" ||
        fail "the SHA256SUMS of the release $tag is not the checksum of the ZIP of commit $1: a person must look at it"
    fi
    "$gh" release upload "$tag" "$work/dist/$zip_name" ||
      fail "could not upload $zip_name"
    published_is "$zip_name" "$work/dist/$zip_name" ||
      fail "the ZIP that was uploaded is not the ZIP that was built"
  fi

  if [ "$has_sums" = no ]; then
    # The checksum of the ZIP that is published, whoever built it.
    rm -rf "$work/sums"
    mkdir "$work/sums"
    "$gh" release download "$tag" --pattern "$zip_name" --dir "$work/sums" ||
      fail "cannot download $zip_name from the release"
    (cd "$work/sums" && sha256sum "$zip_name" > SHA256SUMS)
    "$gh" release upload "$tag" "$work/sums/SHA256SUMS" ||
      fail "could not upload SHA256SUMS"
    published_is SHA256SUMS "$work/sums/SHA256SUMS" ||
      fail "the SHA256SUMS that was uploaded is not the one that was computed"
  fi
  say "completed the release $tag: ZIP was present: $has_zip, SHA256SUMS was present: $has_sums"
}

# --- The decision ---

commit=$(tag_commit "$tag")

if [ -z "$commit" ]; then
  [ "$published" -eq 0 ] ||
    fail "a release $tag is published, but $remote has no tag $tag"
  if [ -n "$latest" ] && lower "$version" "$latest"; then
    fail "the version is $version, below the latest tag, v$latest"
  fi
  if [ "$changelog" = unreleased ]; then
    done_nothing "version $version has no tag, and its section of the changelog is still Unreleased"
  fi
  git merge-base --is-ancestor "$head" "refs/remotes/$remote/$branch" ||
    fail "the commit to release, $head, is not in $branch of $remote"
  publish "$head"
  exit 0
fi

# The tag exists: everything from here on is about the tagged commit.
git merge-base --is-ancestor "$commit" "refs/remotes/$remote/$branch" ||
  fail "$tag points to $commit, which is not in $branch"
export_commit "$commit" "$work/tagged"
tagged=$("$root/scripts/check_version.sh" "$work/tagged") ||
  fail "$tag points to $commit, whose manifests and changelog do not agree"
[ "${tagged%% *}" = "$version" ] ||
  fail "$tag points to $commit, whose manifests have version ${tagged%% *}"

if [ "$published" -eq 0 ]; then
  say "$tag exists and has no published release: creating it from the tagged commit"
  publish "$commit"
elif [ "$drafts" -gt 0 ]; then
  # gh finds a release by the name of its tag, and with both it may take
  # either: nothing that names the tag is safe to run.
  fail "$drafts draft(s) named $tag exist next to the published release: delete them by hand"
else
  complete_release "$commit"
fi
