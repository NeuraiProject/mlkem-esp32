#!/bin/sh
# Run the host tests from a clean copy of the repository, without network.
#
# Shows that test/host/run.sh needs nothing but what is in the repository
# and the pinned files: no checkout of mlkem-native, no ignored or leftover
# file, nothing else downloaded.
#
#   test/host/clean_copy.sh           the files a commit made now would hold:
#                                     the tracked ones and the new ones that
#                                     git does not ignore, as they are in the
#                                     working tree. The index is not touched.
#   test/host/clean_copy.sh --clone   a clone of the local repository: exactly
#                                     what has been committed
#
# The copy is made in a temporary directory, and run.sh runs there with a
# minimal environment, inside a network namespace that has no interfaces
# (unshare -rn). Where unprivileged user namespaces are not available, pass
# --allow-network to run without that isolation.
#
# The pinned files (test vectors and kyber-py: see scripts/pinned.py) are
# not in the repository. Before the network is cut, the copy's own
# scripts/pinned.py downloads the ones that are missing into the cache of
# this checkout (test/.cache, or MLKEM_PINNED_DIR) and checks them all
# against the copy's scripts/pinned.sha256. The isolated run then reads that
# directory with downloads forbidden.
#
# MLKEM_REQUIRE_32BIT is passed on to run.sh.
#
# SPDX-License-Identifier: Apache-2.0

set -eu

# One collation order for sort and comm, whatever the user's locale.
LC_ALL=C
export LC_ALL

root=$(cd "$(dirname "$0")/../.." && pwd)
mode=tree
isolate=yes
for arg in "$@"; do
  case $arg in
    --clone) mode=clone ;;
    --allow-network) isolate=no ;;
    *)
      echo "usage: $0 [--clone] [--allow-network]" >&2
      exit 2
      ;;
  esac
done

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir "$work/home"

if [ "$mode" = clone ]; then
  git clone -q --no-hardlinks "$root" "$work/repo"
  echo "clean copy: clone of $(git -C "$work/repo" rev-parse HEAD)"
else
  # Tracked files and untracked files that are not ignored, minus those
  # deleted from the working tree, which git still lists as tracked.
  (cd "$root" && git ls-files --cached --others --exclude-standard -z) | sort -z > "$work/listed"
  (cd "$root" && git ls-files --deleted -z) | sort -z > "$work/deleted"
  comm -z -23 "$work/listed" "$work/deleted" > "$work/files"
  mkdir "$work/repo"
  (cd "$root" && tar --null --files-from="$work/files" -cf -) | tar -xf - -C "$work/repo"
  echo "clean copy: $(tr -cd '\0' < "$work/files" | wc -c) files of the working tree"
fi

cd "$work/repo"

cache=${MLKEM_PINNED_DIR:-$root/test/.cache}
mkdir -p "$cache"
cache=$(cd "$cache" && pwd)
echo "pinned files: $cache"
"${PYTHON:-python3}" -B scripts/pinned.py --dir "$cache"

run() {
  "$@" env -i PATH=/usr/bin:/bin HOME="$work/home" LANG=C.UTF-8 \
    MLKEM_PINNED_DIR="$cache" MLKEM_PINNED_OFFLINE=1 \
    MLKEM_REQUIRE_32BIT="${MLKEM_REQUIRE_32BIT:-0}" test/host/run.sh
}

if [ "$isolate" = yes ]; then
  unshare -rn true 2> /dev/null || {
    echo "unshare -rn is not available here; pass --allow-network to run without network isolation" >&2
    exit 1
  }
  echo "running test/host/run.sh without network"
  run unshare -rn
else
  echo "running test/host/run.sh WITHOUT network isolation"
  run
fi
