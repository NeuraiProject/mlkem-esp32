#!/bin/sh
# Re-vendor the mlkem-native sources and tests.
#
#   scripts/update_mlkem_native.sh <ref>         fetch a tag or commit from GitHub
#   scripts/update_mlkem_native.sh <ref> <dir>   use an existing, clean checkout of it
#
# Copies, without modification:
#
#   - into src/mlkem-native/: the portable C implementation (mlkem/src, without the native/
#     backends, which is what upstream's README prescribes for a C-only
#     build), the public header mlkem_native.h and the license;
#   - into test/upstream/: upstream's own tests of the core (KAT generator,
#     functional test, unit test), their deterministic test RNG, the expected
#     test vectors, and META.yml, which holds the KAT hashes. Each file keeps
#     the path it has upstream, because the tests include one another by
#     relative path.
#
# Vendored files that upstream no longer has are removed. The result is
# recorded in upstream/UPSTREAM.sha256, which scripts/check_upstream.sh verifies.
#
# The port's own files are not touched. In particular
# src/mlkem_native_config.h is the port's configuration: after an update,
# compare it with the new upstream mlkem/mlkem_native_config.h and merge new
# options by hand. Then run test/host/run.sh and update upstream/UPSTREAM.md.
#
# SPDX-License-Identifier: Apache-2.0

set -eu

url=https://github.com/pq-code-package/mlkem-native
ref=${1:?usage: $0 <tag-or-commit> [path-to-checkout]}
root=$(cd "$(dirname "$0")/.." && pwd)
manifest="$root/upstream/UPSTREAM.sha256"

if [ $# -ge 2 ]; then
  up=$(cd "$2" && pwd)
  if [ -n "$(git -C "$up" status --porcelain)" ]; then
    echo "the checkout has local changes: $up" >&2
    exit 1
  fi
  want=$(git -C "$up" rev-parse --verify -q "$ref^{commit}") || {
    echo "the checkout does not know $ref: $up" >&2
    exit 1
  }
  if [ "$want" != "$(git -C "$up" rev-parse HEAD)" ]; then
    echo "the checkout is not at $ref: $up" >&2
    exit 1
  fi
else
  up=$(mktemp -d)
  trap 'rm -rf "$up"' EXIT
  git init -q "$up"
  git -C "$up" fetch -q --depth 1 "$url" "$ref"
  git -C "$up" checkout -q FETCH_HEAD
fi
[ -f "$up/mlkem/mlkem_native.h" ] || {
  echo "not an mlkem-native checkout: $up" >&2
  exit 1
}
commit=$(git -C "$up" rev-parse HEAD)

# Upstream's tests of the core that this library runs unmodified, and what
# they need.
tests="
test/src/gen_KAT.c
test/src/test_mlkem.c
test/src/test_unit.c
test/src/test_common.h
test/notrandombytes/notrandombytes.c
test/notrandombytes/notrandombytes.h
test/test_vectors/expected_test_vectors.h
META.yml
"

# "upstream-path local-path" for every vendored file.
files=$(
  cd "$up"
  for f in mlkem/src/*.c mlkem/src/*.h mlkem/src/*.inc; do
    echo "$f src/mlkem-native/${f#mlkem/src/}"
  done
  for f in mlkem/src/fips202/*.c mlkem/src/fips202/*.h; do
    echo "$f src/mlkem-native/${f#mlkem/src/}"
  done
  echo "mlkem/mlkem_native.h src/mlkem-native/mlkem_native.h"
  echo "LICENSE src/mlkem-native/LICENSE.mlkem-native"
  for f in $tests; do
    echo "$f test/upstream/$f"
  done
)
echo "$files" | while read -r upstream _; do
  [ -f "$up/$upstream" ] || {
    echo "upstream no longer has $upstream" >&2
    exit 1
  }
done

# Drop what the previous import brought in and upstream no longer has.
if [ -f "$manifest" ]; then
  grep -v '^#' "$manifest" | while read -r _ local _; do
    echo "$files" | grep -q " $local\$" || {
      echo "removing $local (no longer upstream)"
      rm -f "$root/$local"
    }
  done
fi

{
  echo "# Files vendored from mlkem-native: sha256, local path, upstream path."
  echo "# Written by scripts/update_mlkem_native.sh; do not edit by hand."
  echo "# ref: $ref"
  echo "# commit: $commit"
  echo "$files" | while read -r upstream local; do
    mkdir -p "$(dirname "$root/$local")"
    cp "$up/$upstream" "$root/$local"
    echo "$(sha256sum "$root/$local" | cut -d' ' -f1)  $local  $upstream"
  done
} > "$manifest.new"
mv "$manifest.new" "$manifest"

# The level-dependent sources must be exactly the ones that mlkem512_build.c
# and mlkem1024_build.c include: those that upstream does not guard with
# MLK_CONFIG_MULTILEVEL_NO_SHARED.
dependent=$(grep -L 'MLK_CONFIG_MULTILEVEL_NO_SHARED' "$up"/mlkem/src/*.c |
  xargs -n1 basename | sort | tr '\n' ' ')
for unit in mlkem512_build.c mlkem1024_build.c; do
  if [ ! -f "$root/src/$unit" ]; then
    echo "WARNING: src/$unit is missing" >&2
    continue
  fi
  included=$(sed -n 's|^#include "mlkem-native/\(.*\.c\)"$|\1|p' "$root/src/$unit" | sort | tr '\n' ' ')
  if [ "$included" != "$dependent" ]; then
    echo "WARNING: src/$unit includes: $included" >&2
    echo "         level-dependent upstream sources are: $dependent" >&2
  fi
done

# The vendored tests may only include, by relative path, files that are
# vendored too. test_namespace.h is the exception: test/host/adapters/ has
# the port's version of it.
echo "$files" | while read -r upstream _; do
  case $upstream in
    test/*) ;;
    *) continue ;;
  esac
  sed -n 's/^#include "\(.*\)"$/\1/p' "$up/$upstream" | while read -r inc; do
    [ "$inc" = "test_namespace.h" ] && continue
    target=$(realpath -m --relative-to="$up" "$up/$(dirname "$upstream")/$inc")
    echo "$files" | grep -q "^$target " ||
      echo "WARNING: $upstream includes \"$inc\", which is not vendored" >&2
  done
done

echo "vendored mlkem-native $ref ($commit): $(echo "$files" | wc -l) files"
echo "now review: diff -u <upstream>/mlkem/mlkem_native_config.h src/mlkem_native_config.h"
