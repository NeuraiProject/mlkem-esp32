#!/bin/sh
# Host test suite for Linux.
#
# Everything is built under AddressSanitizer and UndefinedBehaviorSanitizer,
# except where a step says otherwise. It runs:
#
#   1. upstream      the vendored mlkem-native files are untouched
#   2. pre-check     the sanitizers of this toolchain do stop a program
#   3. block A       mlkem-native's own tests, unmodified, against the core as
#                    this library configures it, for ML-KEM-512, 768 and 1024:
#                      KAT          gen_KAT.c; the SHA-256 of its output must
#                                   be the kat-sha256 that upstream publishes
#                                   in META.yml
#                      functional   test_mlkem.c
#                      unit         test_unit.c
#   4. smoke         round trips through the three wrapper classes and
#                    through the C API of the port
#   5. link checks   each parameter set alone and the three together, through
#                    both interfaces and through the NVS classes; the linker
#                    must keep the parameter sets the program uses and no
#                    other. Built like firmware, without sanitizers
#   6. API contract  what mlkem_esp32.h promises, through both interfaces:
#                    lengths checked before the core is entered, outputs zero
#                    after every error, implicit rejection
#   7. block B       the official test vectors through the API of the port:
#                    NIST ACVP (501 cases) and Wycheproof (1725 cases), at
#                    pinned revisions. Every case read must be executed, none
#                    omitted, and the calls to each function are counted.
#                    Then a second time without network, from the files
#                    already downloaded: same headers, same output
#   8. alloc faults  every allocation made to fail in turn; and the working
#                    memory each operation asks for is exactly what
#                    mlkem-native's MLK_TOTAL_ALLOC_* constants say
#   9. rng faults    every request for randomness made to fail in turn
#  10. random source registration and replacement of the source; and the
#                    machine code of a wipe done with secureZero()
#  11. NVS           the classes that keep a key pair in NVS, against a
#                    stand-in for the ESP-IDF NVS API: every save and
#                    erase cut off at each of its storage operations, what
#                    loads compared byte by byte; damaged records; storage,
#                    memory and randomness failing
#  12. example KAT   the self-test of the sketch examples/mlkem_test_vectors,
#                    built from the files of the sketch: the text of its
#                    known-answer test must be the output of gen_KAT.c in
#                    block A, byte by byte; its NIST ACVP cases must pass;
#                    and the default random source must be back after it,
#                    also when it ends half way. Its two generated headers
#                    must be up to date, and copies of the sketch with one
#                    bit of their data changed must fail
#  13. interop       against kyber-py, an independent implementation: keys
#                    made here and used there, and the reverse
#  14. concurrency   two threads at once, under ThreadSanitizer
#  15. symbols       the code shared by the parameter sets exists once, every
#                    symbol of the library has its prefix, and the generic
#                    randombytes() is neither defined nor called
#  16. release       the scripts that publish a release, test/release/run.sh:
#                    against repositories made on the spot and a stand-in
#                    for the GitHub CLI, what is published and when, and
#                    what every failure half way leaves behind
#  17. board scripts the scripts that judge the tests on a board, without a
#                    board: reboots.py against simulated boards that behave
#                    well and badly, and multiplications.py against
#                    disassembly written for the purpose
#  18. stack build   blocks A and B and steps 4, 6, 8, 9, 11 and 12 again
#                    with the working memory on the stack
#                    (MLKEM_ESP32_USE_STACK)
#  19. serial Keccak the same again with MLK_CONFIG_SERIAL_FIPS202_ONLY, the
#                    option of mlkem-native that docs/measurements.md gives
#                    figures for: the matrix is sampled with one Keccak at a
#                    time
#  20. 32 bits       the same again as a 32-bit program (-m32): pointers and
#                    size_t of the size they have on an ESP32
#
#   test/host/run.sh [build-dir]
#
# Needs a C compiler, a C++ compiler, nm, size and objdump (binutils),
# sha256sum, python3, git, zip and the usual POSIX tools. CC, CXX and PYTHON
# choose the programs; CC and CXX may carry options.
#
# Network: only steps 7, 12 and 13 use files from outside the repository,
# and only scripts/pinned.py fetches them: the first time, into test/.cache,
# which git ignores. Each file is pinned to a revision and checked against
# scripts/pinned.sha256 on every run; a missing file or a wrong hash is a
# failure, never a skipped test. MLKEM_PINNED_DIR names another directory
# and MLKEM_PINNED_OFFLINE=1 forbids downloading.
#
# Step 20 needs the 32-bit libraries of the compiler, sanitizers included
# (gcc-multilib and g++-multilib on Debian and Ubuntu). It starts with the
# pre-check of step 2, built for 32 bits. If that fails, the step is
# announced as NOT EXECUTED and the rest still counts; with
# MLKEM_REQUIRE_32BIT=1, as in CI, it is a failure.
#
# Block A is built in a temporary tree. Upstream's tests include their files
# by paths relative to the mlkem-native repository
# (../../mlkem/src/poly.h, ../notrandombytes/notrandombytes.h, ...), and this
# library keeps the core in src/mlkem-native/. The tree has
# upstream's layout and is made of copies of files of this repository:
#
#   every vendored file      at the upstream path recorded in upstream/UPSTREAM.sha256
#   mlkem/mlkem_native_config.h          src/mlkem_native_config.h
#   mlkem/src/mlkem{512,1024}_build.c    src/mlkem{512,1024}_build.c
#   test/src/test_namespace.h            test/host/adapters/test_namespace.h
#
# There the core is linked with test/host/adapters/ only, which gives it a
# random source (upstream's deterministic test generator) and an allocator:
# block A does not depend on the port's own code.
#
# The other steps test the port. They build the library the way a sketch
# gets it: every .c file under src/, with src/ as the only include
# directory. src/esp32/ needs the ESP32 SDK; rng_host.c and alloc_host.c
# stand in for it. The headers in mock/ stand in for the ESP-IDF NVS API,
# version and heap used by the NVS classes.
#
# SPDX-License-Identifier: Apache-2.0

set -eu

# One collation order for sort and comm, and messages in one language.
LC_ALL=C
export LC_ALL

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
cxx=${CXX:-c++}
python=${PYTHON:-python3}
sanitize="-O2 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"
thread_sanitize="-O2 -g -fsanitize=thread"
# Built like firmware: optimized for size, without sanitizers, one section
# per function, and the linker dropping the sections nothing refers to.
firmware="-Os -ffunction-sections -fdata-sections"
# The warnings upstream builds its own code with (test/mk/config.mk).
upstream_warnings="-std=c99 -Wall -Wextra -Wpedantic -Werror -Wmissing-prototypes
  -Wshadow -Wpointer-arith -Wredundant-decls -Wconversion -Wsign-conversion
  -Wno-long-long -Wno-unknown-pragmas"
port_warnings="-std=c99 -Wall -Wextra -Wpedantic -Werror -Wmissing-prototypes"
cxx_warnings="-std=gnu++11 -Wall -Wextra -Wpedantic -Werror"

# Printed before the name of each step: which build it belongs to.
prefix=""
step() { printf '\n== %s%s\n' "$prefix" "$1"; }
fail() {
  echo "FAILED: $prefix$1" >&2
  exit 1
}

command -v "$python" > /dev/null || fail "$python is needed for the test vectors and the interoperability test"

# Compilations run in the background, one per source file.
pids=""
spawn() {
  "$@" &
  pids="$pids $!"
}
wait_all() {
  failed=0
  for pid in $pids; do
    wait "$pid" || failed=1
  done
  pids=""
  [ "$failed" -eq 0 ] || fail "compilation"
}

############################### The steps ##################################

# precheck <dir> <options> <bits>
# Programs built with the sanitizers and <options> link and run, have
# pointers of <bits> bits, and are stopped by the sanitizers when they
# should be. Says what is wrong and returns 1 otherwise.
precheck() {
  mkdir -p "$1"
  # shellcheck disable=SC2086
  $cc $sanitize $2 $upstream_warnings "$here/sanitizer_check.c" \
    -o "$1/sanitizer_check" > "$1/build_c.log" 2>&1 || {
    echo "a C program does not build with: $cc $sanitize $2"
    sed -n '1,3p' "$1/build_c.log"
    return 1
  }
  # shellcheck disable=SC2086
  $cxx $sanitize $2 $cxx_warnings -pthread "$here/sanitizer_check.cpp" \
    -o "$1/sanitizer_check_cpp" > "$1/build_cpp.log" 2>&1 || {
    echo "a C++ program does not build with: $cxx $sanitize $2"
    sed -n '1,3p' "$1/build_cpp.log"
    return 1
  }
  "$1/sanitizer_check" "$3" || {
    echo "the C program does not run, or is not a $3-bit program"
    return 1
  }
  "$1/sanitizer_check_cpp" "$3" || {
    echo "the C++ program does not run, or is not a $3-bit program"
    return 1
  }
  for program in sanitizer_check sanitizer_check_cpp; do
    if "$1/$program" overflow > "$1/overflow.log" 2>&1 ||
      ! grep -q "AddressSanitizer: heap-buffer-overflow" "$1/overflow.log"; then
      echo "AddressSanitizer did not stop the deliberate overflow of $program"
      return 1
    fi
  done
  if "$1/sanitizer_check" undefined > "$1/undefined.log" 2>&1 ||
    ! grep -q "runtime error: signed integer overflow" "$1/undefined.log"; then
    echo "UndefinedBehaviorSanitizer did not stop the deliberate overflow of an integer"
    return 1
  fi
  echo "AddressSanitizer and UndefinedBehaviorSanitizer stop the deliberate errors, in C and in C++"
}

# block_a <dir> <options>
# mlkem-native's own tests, built in the tree with upstream's layout.
block_a() {
  step "block A: build the core and the adapters"
  mkdir -p "$1/core" "$1/adapters"
  objs=""
  for src in "$tree"/mlkem/src/*.c "$tree"/mlkem/src/fips202/*.c; do
    obj="$1/core/$(echo "${src#"$tree"/mlkem/src/}" | tr '/' '_' | sed 's/\.c$/.o/')"
    # shellcheck disable=SC2086
    spawn $cc $sanitize $2 $upstream_warnings $include -c "$src" -o "$obj"
    objs="$objs $obj"
  done
  obj="$1/adapters/notrandombytes.o"
  # shellcheck disable=SC2086
  spawn $cc $sanitize $2 $upstream_warnings $include -c "$tree/test/notrandombytes/notrandombytes.c" -o "$obj"
  objs="$objs $obj"
  for src in "$here"/adapters/*.c; do
    obj="$1/adapters/adapter_$(basename "$src" .c).o"
    # shellcheck disable=SC2086
    spawn $cc $sanitize $2 $port_warnings $include -I"$tree/test/notrandombytes" -c "$src" -o "$obj"
    objs="$objs $obj"
  done
  wait_all
  echo "$(echo "$objs" | wc -w) objects"

  for level in 512 768 1024; do
    step "block A: ML-KEM-$level"
    for t in gen_KAT test_mlkem test_unit; do
      # shellcheck disable=SC2086
      spawn $cc $sanitize $2 $upstream_warnings $include -DMLK_CONFIG_PARAMETER_SET=$level \
        "$tree/test/src/$t.c" $objs -o "$1/$t$level"
    done
    wait_all

    expected=$(awk -v name="ML-KEM-$level" '
      $1 == "-" && $2 == "name:" { current = $3 }
      $1 == "kat-sha256:" && current == name { print $2 }' "$tree/META.yml")
    [ -n "$expected" ] || fail "no kat-sha256 for ML-KEM-$level in META.yml"
    "$1/gen_KAT$level" > "$1/kat$level.txt" ||
      fail "ML-KEM-$level KAT generator (gen_KAT.c)"
    actual=$(sha256sum "$1/kat$level.txt" | cut -d' ' -f1)
    [ "$actual" = "$expected" ] ||
      fail "ML-KEM-$level KAT: sha256 $actual, META.yml has $expected"
    echo "KAT          $(wc -c < "$1/kat$level.txt") bytes, sha256 $actual = META.yml"

    "$1/test_mlkem$level" > "$1/test_mlkem$level.log" 2>&1 || {
      cat "$1/test_mlkem$level.log"
      fail "ML-KEM-$level functional test (test_mlkem.c)"
    }
    echo "functional   test_mlkem.c passed"

    "$1/test_unit$level" > "$1/test_unit$level.log" 2>&1 || {
      cat "$1/test_unit$level.log"
      fail "ML-KEM-$level unit test (test_unit.c)"
    }
    echo "unit         test_unit.c passed"
  done
}

# build_library <dir> <options>
# Compile the library; the object list is left in $built, and the objects of
# src/ alone, without the two stand-ins for src/esp32/, in $built_src. The
# sources of mlkem-native and of the port get the warnings upstream builds
# with.
build_library() {
  mkdir -p "$1"
  built_src=""
  for src in $(cd "$root" && find src -name '*.c' ! -path 'src/esp32/*' | sort); do
    obj="$1/$(echo "$src" | tr '/' '_' | sed 's/\.c$/.o/')"
    # shellcheck disable=SC2086
    spawn $cc $2 $upstream_warnings -I"$root/src" -c "$root/$src" -o "$obj"
    built_src="$built_src $obj"
  done
  built=$built_src
  for src in rng_host alloc_host; do
    obj="$1/$src.o"
    # shellcheck disable=SC2086
    spawn $cc $2 $port_warnings -I"$root/src" -I"$here" -c "$here/$src.c" -o "$obj"
    built="$built $obj"
  done
  wait_all
}

# port_test <name> <dir> <options> <library objects> [more options]
# Build test/host/<name>.cpp against the library; the program is <dir>/<name>.
port_test() {
  # shellcheck disable=SC2086
  $cxx $sanitize $3 $cxx_warnings -I"$root/src" -I"$here" ${5:-} \
    "$here/$1.cpp" $4 -o "$2/$1"
}

# run_smoke <dir> <options> <library objects>
run_smoke() {
  step "smoke"
  echo "C++ classes"
  port_test smoke "$1" "$2" "$3"
  "$1/smoke" || fail "smoke test, C++ classes"
  echo "C API"
  # shellcheck disable=SC2086
  $cc $sanitize $2 $upstream_warnings -I"$root/src" "$here/smoke_c.c" $3 -o "$1/smoke_c"
  "$1/smoke_c" || fail "smoke test, C API"
}

# run_contract <dir> <options> <library objects>
run_contract() {
  step "API contract"
  port_test api_contract "$1" "$2" "$3"
  "$1/api_contract" || fail "API contract"
}

# run_vectors <dir> <options> <library objects> <directory of the headers>
# The output is left in <dir>/vectors.txt.
run_vectors() {
  port_test vectors "$1" "$2" "$3" "-I$4"
  # shellcheck disable=SC2086
  ${5:-} "$1/vectors" > "$1/vectors.txt" || {
    cat "$1/vectors.txt"
    fail "test vectors"
  }
}

# run_alloc_fault <dir> <options> <library objects>
run_alloc_fault() {
  step "alloc faults"
  port_test alloc_fault "$1" "$2" "$3"
  "$1/alloc_fault" || fail "allocation failures"
}

# run_rng_fault <dir> <options> <library objects>
run_rng_fault() {
  step "rng faults"
  port_test rng_fault "$1" "$2" "$3"
  "$1/rng_fault" || fail "failures of the random source"
}

# run_nvs <dir> <options> <library objects>
run_nvs() {
  step "NVS"
  port_test nvs_test "$1" "$2" "$3" "-I$here/mock"
  "$1/nvs_test" || fail "key storage in NVS"
}

# build_example_kat <dir> <options> <library objects> <directory of the sketch>
# The self-test of a sketch directory, built from its own files; the
# program is <dir>/example_kat.
build_example_kat() {
  mkdir -p "$1"
  port_test example_kat "$1" "$2" "$3" \
    "-I$4 $4/kat.cpp $4/acvp.cpp $4/test_random.cpp"
}

# example_kat <dir> <directory of block A>
# Run <dir>/example_kat against the output of gen_KAT.c that block A left.
example_kat() {
  hashes=""
  for level in 512 768 1024; do
    hashes="$hashes $(sha256sum "$2/kat$level.txt" | cut -d' ' -f1)"
  done
  # shellcheck disable=SC2086
  "$1/example_kat" "$2/kat512.txt" "$2/kat768.txt" "$2/kat1024.txt" $hashes
}

# run_example_kat <dir> <options> <library objects> <directory of block A>
run_example_kat() {
  step "example KAT"
  build_example_kat "$1" "$2" "$3" "$root/examples/mlkem_test_vectors"
  example_kat "$1" "$4" || fail "self-test of the example sketch"
}

# variant <dir> <options>
# Everything that depends on how the library is compiled, again with
# <options>. The test vectors must give the output of the first run, line
# by line.
variant() {
  block_a "$1/blockA" "$2"
  step "port: build the library from src/"
  mkdir -p "$1/port"
  build_library "$1/lib" "$sanitize $2"
  variant_lib=$built
  echo "$(echo "$variant_lib" | wc -w) objects"
  run_smoke "$1/port" "$2" "$variant_lib"
  run_contract "$1/port" "$2" "$variant_lib"
  step "block B: test vectors"
  run_vectors "$1/port" "$2" "$variant_lib" "$out/vectors"
  grep -E '^  cases:|checks,|^ALL PASSED' "$1/port/vectors.txt"
  cmp "$out/port/vectors.txt" "$1/port/vectors.txt" ||
    fail "the test vectors do not give the output of the first run"
  echo "the same output as the first run, line by line"
  run_alloc_fault "$1/port" "$2" "$variant_lib"
  run_rng_fault "$1/port" "$2" "$variant_lib"
  run_nvs "$1/port" "$2" "$variant_lib"
  run_example_kat "$1/port" "$2" "$variant_lib" "$1/blockA"
}

################################ The run ###################################

step "upstream"
"$root/scripts/check_upstream.sh"

step "pre-check of the sanitizers"
precheck "$out/precheck" "" "$(getconf LONG_BIT)" ||
  fail "the sanitizers do not work with this toolchain: nothing below would mean much"

step "block A: tree with upstream's layout"
tree="$out/upstream-tree"
rm -rf "$tree"
mkdir -p "$tree"
grep -v '^#' "$root/upstream/UPSTREAM.sha256" | while read -r _ local upstream; do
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

# The port's build units and configuration include mlkem-native/<file>.
# Resolve those paths to the same sources that upstream tests include.
ln -s src "$tree/mlkem/mlkem-native"
include="-I$tree/mlkem -I$tree/mlkem/src"

block_a "$out/blockA" ""

step "port: build the library from src/"
mkdir -p "$out/port"
build_library "$out/lib" "$sanitize"
lib=$built
echo "$(echo "$lib" | wc -w) objects"

run_smoke "$out/port" "" "$lib"

step "link checks"
build_library "$out/lib-firmware" "$firmware"
firmware_lib=$built
firmware_src=$built_src
for combo in "512" "768" "1024" "512 768 1024"; do
  defs=""
  for level in $combo; do defs="$defs -DUSE_$level"; done
  for interface in "C++ classes" "C API" "NVS classes"; do
    bin="$out/port/link_check"
    if [ "$interface" = "C API" ]; then
      # shellcheck disable=SC2086
      $cc $firmware $upstream_warnings $defs -I"$root/src" \
        "$here/link_check_c.c" $firmware_lib -Wl,--gc-sections -o "$bin"
    elif [ "$interface" = "NVS classes" ]; then
      # shellcheck disable=SC2086
      $cxx $firmware $cxx_warnings $defs -DUSE_NVS -I"$root/src" -I"$here/mock" \
        "$here/link_check.cpp" $firmware_lib -Wl,--gc-sections -o "$bin"
    else
      # shellcheck disable=SC2086
      $cxx $firmware $cxx_warnings $defs -I"$root/src" \
        "$here/link_check.cpp" $firmware_lib -Wl,--gc-sections -o "$bin"
    fi
    nm "$bin" > "$bin.nm"
    for level in 512 768 1024; do
      kept=$(grep -cE " [Tt] (PQCP_MLKEM_NATIVE_MLKEM|mlkem_esp32_)${level}_" "$bin.nm" || true)
      case " $combo " in
        *" $level "*)
          [ "$kept" -gt 0 ] ||
            fail "link check, $interface, $combo: ML-KEM-$level is missing"
          ;;
        *)
          [ "$kept" -eq 0 ] ||
            fail "link check, $interface, $combo: $kept functions of ML-KEM-$level were kept"
          ;;
      esac
    done
    echo "  [PASS] $interface, links with: $combo ($(size "$bin" | awk 'NR == 2 { print $1 }') bytes of code)"
  done
done

run_contract "$out/port" "" "$lib"

step "block B: pinned files"
"$python" -B "$root/scripts/pinned.py" || fail "pinned files"

step "block B: headers"
mkdir -p "$out/vectors"
"$python" -B "$root/scripts/gen_acvp_vectors.py" --out "$out/vectors/acvp_vectors.h" ||
  fail "NIST ACVP vectors"
"$python" -B "$root/scripts/gen_wycheproof_vectors.py" --out "$out/vectors/wycheproof_vectors.h" ||
  fail "Wycheproof vectors"

step "block B: test vectors"
run_vectors "$out/port" "" "$lib" "$out/vectors"
cat "$out/port/vectors.txt"

step "block B: second run, without network"
if unshare -rn true 2> /dev/null; then
  isolated="unshare -rn"
  echo "in a network namespace that has no interfaces (unshare -rn), without downloads"
else
  isolated=""
  echo "without downloads; unshare -rn is not available here, so not isolated from the network"
fi
mkdir -p "$out/vectors-offline" "$out/port-offline"
# shellcheck disable=SC2086
$isolated "$python" -B "$root/scripts/gen_acvp_vectors.py" --offline \
  --out "$out/vectors-offline/acvp_vectors.h" > "$out/vectors-offline/acvp.log" ||
  fail "NIST ACVP vectors, second run"
# shellcheck disable=SC2086
$isolated "$python" -B "$root/scripts/gen_wycheproof_vectors.py" --offline \
  --out "$out/vectors-offline/wycheproof_vectors.h" > "$out/vectors-offline/wycheproof.log" ||
  fail "Wycheproof vectors, second run"
for header in acvp_vectors.h wycheproof_vectors.h; do
  cmp "$out/vectors/$header" "$out/vectors-offline/$header" ||
    fail "$header is not the same in the second run"
done
echo "the same two headers, byte by byte"
run_vectors "$out/port-offline" "" "$lib" "$out/vectors-offline" "$isolated"
grep -E '^  cases:|checks,|^ALL PASSED' "$out/port-offline/vectors.txt"
cmp "$out/port/vectors.txt" "$out/port-offline/vectors.txt" ||
  fail "the test vectors do not give the same output in the second run"
echo "the same output as the first run, line by line"

run_alloc_fault "$out/port" "" "$lib"

run_rng_fault "$out/port" "" "$lib"

step "random source"
port_test rng_test "$out/port" "" "$lib"
"$out/port/rng_test" || fail "random source"
# Compiled like firmware, optimized and without sanitizers, then read.
body() { objdump -dr "$out/port/wipe_check.o" | awk "/<$1>:/{on=1;next} /^\$/{on=0} on"; }
for optimization in -O2 -Os; do
  # shellcheck disable=SC2086
  $cxx $cxx_warnings $optimization -ffunction-sections -I"$root/src" \
    -c "$here/wipe_check.cpp" -o "$out/port/wipe_check.o"
  [ -n "$(body wipe_with_secure_zero)" ] || fail "wipe_check.cpp: no machine code found to read"
  if body wipe_with_secure_zero | grep -q mlkem_esp32_secure_zero; then
    echo "  [PASS] $optimization: the secureZero() wipe is in the machine code"
  else
    fail "$optimization: the secureZero() wipe was optimized away"
  fi
  if body wipe_with_memset | grep -q memset; then
    echo "  [note] $optimization: this compiler kept the memset() wipe"
  else
    echo "  [note] $optimization: this compiler removed the memset() wipe, as expected"
  fi
done

run_nvs "$out/port" "" "$lib"

step "example KAT: generated headers"
sketch="$root/examples/mlkem_test_vectors"
"$python" -B "$root/scripts/gen_kat_header.py" --check ||
  fail "kat_data.h of the example sketch"
"$python" -B "$root/scripts/gen_acvp_vectors.py" --subset --check \
  --out "$sketch/acvp_vectors.h" > "$out/port/acvp_subset.log" || {
  cat "$out/port/acvp_subset.log"
  fail "acvp_vectors.h of the example sketch"
}
tail -n 1 "$out/port/acvp_subset.log"

run_example_kat "$out/port" "" "$lib" "$out/blockA"

step "example KAT: wrong data is noticed"
# A copy of the sketch for each change; the self-test built from it must
# fail, and say what a board would see.
#   wrong <what wrong_data.py changes> <what the self-test must print>
wrong() {
  copy="$out/example-wrong/$1"
  rm -rf "$copy"
  mkdir -p "$copy"
  cp "$sketch"/* "$copy"
  "$python" -B "$here/wrong_data.py" "$copy" "$1" > "$copy/changed.log" ||
    fail "wrong_data.py $1"
  build_example_kat "$copy/bin" "" "$lib" "$copy"
  if example_kat "$copy/bin" "$out/blockA" > "$copy/run.log" 2>&1; then
    fail "the self-test passes with wrong data ($1)"
  fi
  grep -qF "$2" "$copy/run.log" || {
    cat "$copy/run.log"
    fail "the self-test fails with wrong data ($1), but not as expected: $2"
  }
  echo "  [PASS] $(cat "$copy/changed.log"): $(grep -c '^  \[FAIL\]' "$copy/run.log") checks fail, among them: $2"
}
wrong coins "ML-KEM-512, known-answer test: the text is the output of gen_KAT.c, byte by byte (first difference at byte 5)"
wrong sha256 "ML-KEM-768, known-answer test: the SHA-256 the sketch compares with is the SHA-256 of that output"
wrong secret "tgId 4, ML-KEM-512, decapsulation, VAL, tcId 76: wrong shared secret"
wrong key "tgId 1, ML-KEM-512, keyGen, AFT, tcId 1: wrong secret key"

step "interoperability"
port_test interop_tool "$out/port" "" "$lib"
"$python" -B "$here/interop.py" --tool "$out/port/interop_tool" || fail "interoperability"

step "concurrency"
# ThreadSanitizer needs the address space laid out its own way, and stops
# where the kernel randomizes addresses over too many bits. Without
# randomization it always can.
if setarch "$(uname -m)" -R true 2> /dev/null; then
  fixed="setarch $(uname -m) -R"
else
  fixed=""
fi
# shellcheck disable=SC2086
$cxx $thread_sanitize $cxx_warnings -pthread "$here/sanitizer_check.cpp" -o "$out/port/thread_check"
# shellcheck disable=SC2086
if $fixed "$out/port/thread_check" race > "$out/port/thread_check.log" 2>&1 ||
  ! grep -q "ThreadSanitizer: data race" "$out/port/thread_check.log"; then
  sed -n '1,5p' "$out/port/thread_check.log"
  fail "ThreadSanitizer did not stop a deliberate data race: the step would mean nothing"
fi
echo "ThreadSanitizer stops a deliberate data race"
build_library "$out/lib-thread" "$thread_sanitize"
# shellcheck disable=SC2086
$cxx $thread_sanitize $cxx_warnings -pthread -I"$root/src" -I"$here" \
  "$here/concurrency.cpp" $built -o "$out/port/concurrency"
# shellcheck disable=SC2086
$fixed "$out/port/concurrency" || fail "concurrency"

step "symbols"
# On the library as firmware gets it: the objects of src/ built for the link
# checks, without the stand-ins for src/esp32/.
sym="$out/symbols"
mkdir -p "$sym"
# shellcheck disable=SC2086
nm -g --defined-only $firmware_src | awk 'NF == 3 { print $3 }' | sort > "$sym/defined"
# shellcheck disable=SC2086
nm -u $firmware_src | awk 'NF == 2 && $1 == "U" { print $2 }' | sort -u > "$sym/undefined"
[ -s "$sym/defined" ] || fail "symbols: nm lists nothing"

uniq -d "$sym/defined" > "$sym/twice"
[ ! -s "$sym/twice" ] || {
  cat "$sym/twice"
  fail "symbols: defined more than once"
}
grep -vE '^(PQCP_MLKEM_NATIVE_MLKEM(512|768|1024)?_|mlkem_esp32_)' "$sym/defined" > "$sym/foreign" || true
[ ! -s "$sym/foreign" ] || {
  cat "$sym/foreign"
  fail "symbols: global symbols without the prefix of the library"
}
sed -n 's/^PQCP_MLKEM_NATIVE_MLKEM_//p' "$sym/defined" > "$sym/shared"
for level in 512 768 1024; do
  sed -n "s/^PQCP_MLKEM_NATIVE_MLKEM${level}_//p" "$sym/defined" > "$sym/level$level"
  [ -s "$sym/level$level" ] || fail "symbols: nothing defined for ML-KEM-$level"
  comm -12 "$sym/shared" "$sym/level$level" > "$sym/copies$level"
  [ ! -s "$sym/copies$level" ] || {
    cat "$sym/copies$level"
    fail "symbols: ML-KEM-$level has its own copy of shared code"
  }
  for name in keypair keypair_derand enc enc_derand dec check_pk check_sk; do
    grep -qx "$name" "$sym/level$level" ||
      fail "symbols: ML-KEM-$level does not define $name"
  done
done
[ -s "$sym/shared" ] || fail "symbols: no shared code"
echo "$(wc -l < "$sym/shared") symbols of shared code, defined once; $(wc -l < "$sym/level512"), $(wc -l < "$sym/level768") and $(wc -l < "$sym/level1024") more for ML-KEM-512, 768 and 1024, none of them a copy of shared code"
echo "$(wc -l < "$sym/defined") global symbols, all starting with PQCP_MLKEM_NATIVE_MLKEM or mlkem_esp32_"

if grep -qx randombytes "$sym/defined" "$sym/undefined"; then
  fail "symbols: the library defines or calls the generic randombytes()"
fi
echo "randombytes() is neither defined nor called"
# What the library leaves for the platform to define: src/esp32/ on an
# ESP32, rng_host.c and alloc_host.c here.
comm -23 "$sym/undefined" "$sym/defined" | grep -E '^(PQCP_|mlkem_)' > "$sym/platform" || true
printf '%s\n' mlkem_esp32_alloc mlkem_esp32_default_rng mlkem_esp32_free > "$sym/platform.expected"
cmp -s "$sym/platform" "$sym/platform.expected" || {
  cat "$sym/platform"
  fail "symbols: the functions left for the platform are not mlkem_esp32_alloc, mlkem_esp32_default_rng and mlkem_esp32_free"
}
echo "left for the platform: $(tr '\n' ' ' < "$sym/platform")"

step "release"
PYTHON="$python" "$root/test/release/run.sh" "$out/release" || fail "release"

step "board scripts"
# board_script <script>: its --self-test; only its verdict is shown.
board_script() {
  "$python" -B "$root/$1" --self-test > "$out/board-scripts.log" 2>&1 || {
    cat "$out/board-scripts.log"
    fail "self-test of $1"
  }
  echo "$1: $(tail -n 1 "$out/board-scripts.log")"
}
board_script test/nvs_device/reboots.py
board_script test/bench_device/multiplications.py

prefix="stack build: "
variant "$out/stack" "-DMLKEM_ESP32_USE_STACK"
prefix=""

prefix="serial Keccak: "
variant "$out/serial" "-DMLK_CONFIG_SERIAL_FIPS202_ONLY"
prefix=""

prefix="32 bits: "
step "pre-check"
if precheck "$out/m32/precheck" "-m32" 32 > "$out/m32.log" 2>&1; then
  cat "$out/m32.log"
  variant "$out/m32" "-m32"
  m32="executed"
elif [ "${MLKEM_REQUIRE_32BIT:-0}" != 0 ]; then
  cat "$out/m32.log"
  fail "this step is required here (MLKEM_REQUIRE_32BIT) and cannot run: the compiler needs its 32-bit libraries, sanitizers included (gcc-multilib and g++-multilib)"
else
  cat "$out/m32.log"
  echo "  [NOT EXECUTED] the compiler cannot build 32-bit programs with the sanitizers here"
  echo "                 (gcc-multilib and g++-multilib). Nothing was tested as a 32-bit program."
  m32="NOT EXECUTED"
fi
prefix=""

if [ "$m32" = executed ]; then
  printf '\nALL HOST TESTS PASSED\n'
else
  printf '\nALL HOST TESTS PASSED, except the 32-bit step, which was NOT EXECUTED\n'
fi
