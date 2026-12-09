#!/bin/sh
# Host test suite for Linux.
#
# Builds the core under AddressSanitizer and UndefinedBehaviorSanitizer and
# runs:
#
#   1. upstream   the vendored mlkem-native files are untouched
#   2. block A    mlkem-native's own tests, unmodified, against the core as
#                 this library configures it, for ML-KEM-512, 768 and 1024:
#                   KAT          gen_KAT.c; the SHA-256 of its output must be
#                                the kat-sha256 that upstream publishes in
#                                META.yml
#                   functional   test_mlkem.c
#                   unit         test_unit.c
#
#   test/host/run.sh [build-dir]
#
# Needs a C compiler, sha256sum and the usual POSIX tools. No network access.
#
# Block A is built in a temporary tree. Upstream's tests include their files
# by paths relative to the mlkem-native repository
# (../../mlkem/src/poly.h, ../notrandombytes/notrandombytes.h, ...), and this
# library keeps the core in src/, not in mlkem/src/. So the tree has
# upstream's layout and is made of copies of files of this repository:
#
#   every vendored file      at the upstream path recorded in UPSTREAM.sha256
#   mlkem/mlkem_native_config.h          src/mlkem_native_config.h
#   mlkem/src/mlkem{512,1024}_build.c    src/mlkem{512,1024}_build.c
#   test/src/test_namespace.h            test/host/adapters/test_namespace.h
#
# The core is linked with test/host/adapters/ only, which gives it a random
# source (upstream's deterministic test generator) and an allocator.
#
# SPDX-License-Identifier: Apache-2.0

set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)

if [ $# -ge 1 ]; then
  mkdir -p "$1"
  out=$(cd "$1" && pwd)
else
  out=$(mktemp -d)
  trap 'rm -rf "$out"' EXIT
fi

cc=${CC:-cc}
sanitize="-O2 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"
# The warnings upstream builds its own code with (test/mk/config.mk).
upstream_warnings="-std=c99 -Wall -Wextra -Wpedantic -Werror -Wmissing-prototypes
  -Wshadow -Wpointer-arith -Wredundant-decls -Wconversion -Wsign-conversion
  -Wno-long-long -Wno-unknown-pragmas"
port_warnings="-std=c99 -Wall -Wextra -Wpedantic -Werror -Wmissing-prototypes"

step() { printf '\n== %s\n' "$1"; }
fail() {
  echo "FAILED: $1" >&2
  exit 1
}

step "upstream"
"$root/scripts/check_upstream.sh"

step "block A: tree with upstream's layout"
tree="$out/upstream-tree"
rm -rf "$tree"
mkdir -p "$tree"
grep -v '^#' "$root/UPSTREAM.sha256" | while read -r _ local upstream; do
  mkdir -p "$tree/$(dirname "$upstream")"
  cp "$root/$local" "$tree/$upstream"
done
# The port's files go where upstream has none: they must not replace a
# vendored file.
place() {
  [ ! -e "$tree/$2" ] || fail "$2 is a vendored file; $1 would replace it"
  cp "$root/$1" "$tree/$2"
}
place src/mlkem_native_config.h mlkem/mlkem_native_config.h
place src/mlkem512_build.c mlkem/src/mlkem512_build.c
place src/mlkem1024_build.c mlkem/src/mlkem1024_build.c
place test/host/adapters/test_namespace.h test/src/test_namespace.h
echo "$(find "$tree" -type f | wc -l) files in $tree"

# -Imlkem is how upstream finds the configuration; -Imlkem/src is where the
# port's configuration finds sys.h, which sits next to it in src/.
include="-I$tree/mlkem -I$tree/mlkem/src"

step "block A: build the core and the adapters"
mkdir -p "$out/core" "$out/adapters" "$out/blockA"
objs=""
for src in "$tree"/mlkem/src/*.c "$tree"/mlkem/src/fips202/*.c; do
  obj="$out/core/$(echo "${src#"$tree"/mlkem/src/}" | tr '/' '_' | sed 's/\.c$/.o/')"
  # shellcheck disable=SC2086
  $cc $sanitize $upstream_warnings $include -c "$src" -o "$obj"
  objs="$objs $obj"
done
obj="$out/adapters/notrandombytes.o"
# shellcheck disable=SC2086
$cc $sanitize $upstream_warnings $include -c "$tree/test/notrandombytes/notrandombytes.c" -o "$obj"
objs="$objs $obj"
for src in "$here"/adapters/*.c; do
  obj="$out/adapters/adapter_$(basename "$src" .c).o"
  # shellcheck disable=SC2086
  $cc $sanitize $port_warnings $include -I"$tree/test/notrandombytes" -c "$src" -o "$obj"
  objs="$objs $obj"
done
echo "$(echo "$objs" | wc -w) objects"

for level in 512 768 1024; do
  step "block A: ML-KEM-$level"
  for t in gen_KAT test_mlkem test_unit; do
    # shellcheck disable=SC2086
    $cc $sanitize $upstream_warnings $include -DMLK_CONFIG_PARAMETER_SET=$level \
      "$tree/test/src/$t.c" $objs -o "$out/blockA/$t$level"
  done

  expected=$(awk -v name="ML-KEM-$level" '
    $1 == "-" && $2 == "name:" { current = $3 }
    $1 == "kat-sha256:" && current == name { print $2 }' "$tree/META.yml")
  [ -n "$expected" ] || fail "no kat-sha256 for ML-KEM-$level in META.yml"
  "$out/blockA/gen_KAT$level" > "$out/blockA/kat$level.txt" ||
    fail "ML-KEM-$level KAT generator (gen_KAT.c)"
  actual=$(sha256sum "$out/blockA/kat$level.txt" | cut -d' ' -f1)
  [ "$actual" = "$expected" ] ||
    fail "ML-KEM-$level KAT: sha256 $actual, META.yml has $expected"
  echo "KAT          $(wc -c < "$out/blockA/kat$level.txt") bytes, sha256 $actual = META.yml"

  "$out/blockA/test_mlkem$level" > "$out/blockA/test_mlkem$level.log" 2>&1 || {
    cat "$out/blockA/test_mlkem$level.log"
    fail "ML-KEM-$level functional test (test_mlkem.c)"
  }
  echo "functional   test_mlkem.c passed"

  "$out/blockA/test_unit$level" > "$out/blockA/test_unit$level.log" 2>&1 || {
    cat "$out/blockA/test_unit$level.log"
    fail "ML-KEM-$level unit test (test_unit.c)"
  }
  echo "unit         test_unit.c passed"
done

printf '\nALL HOST TESTS PASSED\n'
