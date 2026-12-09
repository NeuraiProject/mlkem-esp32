#!/bin/sh
# Build all the firmware with PlatformIO. Nothing is flashed: this checks
# that everything compiles for every board, without a warning in the files of
# this repository.
#
#   test/build_firmware.sh [--out <dir>] [board ...]
#
# The boards, all three by default:
#
#   esp32dev             ESP32      Xtensa
#   esp32-s3-devkitc-1   ESP32-S3   Xtensa
#   esp32-c3-devkitm-1   ESP32-C3   RISC-V
#
# For each board it builds:
#
#   - the projects of test/: build_variants, bench_device, nvs_device and
#     coexist_mldsa, every environment their platformio.ini has for the
#     board. That includes the builds with the working memory on the stack
#     (MLKEM_ESP32_USE_STACK) and with the serial Keccak;
#   - the sketches of examples/, each one as a project of its own against
#     src/ (pio ci), with -Wall -Wextra; and mlkem_test_vectors a second
#     time with MLKEM_ESP32_USE_STACK.
#
# A warning in a file of PlatformIO's packages (the Arduino core, ESP-IDF)
# or of mldsa-esp32 does not count; any other warning is a failure.
#
# The sketches are built from the repository here. test/package/run.sh builds
# them from the installed package, which is what a user gets.
#
# Everything is built in <dir>, a temporary directory unless --out names
# one, and nothing is written inside the repository.
#
# The builds share their objects through PlatformIO's build cache, which
# starts empty on every run, in <dir>/cache. An object that comes from the
# cache is not compiled again, so its warnings are not printed again: a
# warning shows in the first build that compiles the file, and not in the
# ones after it. That is enough for the verdict of a run, and it is the
# reason why a cache of an earlier run is never used, whatever
# PLATFORMIO_BUILD_CACHE_DIR says.
#
# Which Arduino-ESP32 this builds against is decided by the espressif32
# platform that PlatformIO has installed; the script prints it at the end.
#
# Needs PlatformIO: the command named by PIO, or pio, or the one of
# ~/.platformio/penv. Network: PlatformIO downloads the platform and the
# toolchains the first time, and coexist_mldsa takes mldsa-esp32 from
# GitHub.
#
# SPDX-License-Identifier: Apache-2.0

set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
all_boards="esp32dev esp32-s3-devkitc-1 esp32-c3-devkitm-1"
projects="build_variants bench_device nvs_device coexist_mldsa"
warnings="-Wall -Wextra"

fail() {
  echo "FAILED: $1" >&2
  exit 1
}

out=""
boards=""
while [ $# -gt 0 ]; do
  case $1 in
    --out)
      [ $# -ge 2 ] || fail "--out needs a directory"
      out=$2
      shift 2 ;;
    -*)
      echo "usage: $0 [--out <dir>] [board ...]" >&2
      exit 2 ;;
    *)
      case " $all_boards " in
        *" $1 "*) boards="$boards $1" ;;
        *) fail "unknown board $1; the boards are: $all_boards" ;;
      esac
      shift ;;
  esac
done
[ -n "$boards" ] || boards=$all_boards

if [ -n "${PIO:-}" ]; then
  pio=$PIO
elif command -v pio > /dev/null; then
  pio=pio
elif [ -x "$HOME/.platformio/penv/bin/pio" ]; then
  pio=$HOME/.platformio/penv/bin/pio
else
  fail "PlatformIO is needed: pio is not in the PATH, and PIO does not name it"
fi

if [ -z "$out" ]; then
  out=$(mktemp -d)
  trap 'rm -rf "$out"' EXIT
else
  mkdir -p "$out"
  out=$(cd "$out" && pwd)
fi
rm -rf "$out/logs" "$out/cache"
mkdir -p "$out/logs"
PLATFORMIO_BUILD_CACHE_DIR=$out/cache
export PLATFORMIO_BUILD_CACHE_DIR

builds=0
failures=""

# Print the warnings of a build log that count. A compiler warning starts
# with the file it is in; the ones in PlatformIO's packages and in
# mldsa-esp32 are left out. The linker's and PlatformIO's own warnings do
# not start with a file, and count. Fails if there is none.
our_warnings() {
  grep 'warning:' |
    grep -v -E '^[^:]*/packages/[^:]*:[0-9]+:[0-9]+: warning:' |
    grep -v -E '^[^:]*/libdeps/[^/:]*/mldsa/[^:]*:[0-9]+:[0-9]+: warning:'
}

# Run one build with its output in a log. It passes if the command succeeds
# and the log has no warning in a file of ours.
build() {                 # <name> <command...>
  # The variables of a function are those of the script: the names here are
  # not used anywhere else.
  build_name=$1
  shift
  build_log="$out/logs/$build_name.log"
  builds=$((builds + 1))
  build_start=$(date +%s)
  if ! "$@" > "$build_log" 2>&1; then
    echo "[FAIL] $build_name"
    tail -n 40 "$build_log" | sed 's/^/         /'
    failures="$failures $build_name"
    return 0
  fi
  if our_warnings < "$build_log" > "$out/logs/$build_name.warnings"; then
    echo "[FAIL] $build_name: $(wc -l < "$out/logs/$build_name.warnings") warnings"
    head -n 20 "$out/logs/$build_name.warnings" | sed 's/^/         /'
    failures="$failures $build_name"
    return 0
  fi
  echo "[ OK ] $build_name ($(($(date +%s) - build_start)) s)"
}

# The environments a project has for a board: the one named like the board
# and those named <board>-<something>.
environments() {          # <project> <board>
  sed -n 's/^\[env:\(.*\)\]$/\1/p' "$root/test/$1/platformio.ini" |
    grep -E -e "^$2(-[a-z]+)?\$" || true
}

for board in $boards; do
  printf '\n== %s\n' "$board"

  for project in $projects; do
    envs=$(environments "$project" "$board")
    [ -n "$envs" ] || fail "test/$project has no environment for $board"
    options=""
    for env in $envs; do
      options="$options -e $env"
    done
    # The workspace, where the build and the downloaded libraries go, is
    # per project and outside the repository.
    # shellcheck disable=SC2086
    PLATFORMIO_WORKSPACE_DIR="$out/$project" \
      build "$project-$board" "$pio" run -d "$root/test/$project" $options
    rm -rf "$out/$project/build"
  done

  for sketch in "$root"/examples/*/; do
    sketch=${sketch%/}
    name=$(basename "$sketch")
    # A directory that is there already would keep sources of an earlier
    # build.
    rm -rf "$out/sketch"
    build "$name-$board" "$pio" ci "$sketch" --lib "$root/src" \
      --board "$board" --build-dir "$out/sketch" \
      --project-option "build_flags=$warnings"
    if [ "$name" = mlkem_test_vectors ]; then
      rm -rf "$out/sketch"
      build "$name-$board-stack" "$pio" ci "$sketch" --lib "$root/src" \
        --board "$board" --build-dir "$out/sketch" \
        --project-option "build_flags=$warnings -DMLKEM_ESP32_USE_STACK"
    fi
  done
done

printf '\n== built with\n'
cat "$out"/logs/*.log |
  sed -n -e 's/^PLATFORM: \([^>]*[^> ]\) *>.*/\1/p' \
    -e 's/^ *- \(framework-arduinoespressif32 @ [^ ]*\).*/\1/p' \
    -e 's/^ *- \(toolchain-[^ ]* @ [^ ]*\).*/\1/p' | sort -u

echo
if [ -n "$failures" ]; then
  echo "FAILED: $(echo "$failures" | wc -w) of $builds builds:$failures" >&2
  exit 1
fi
echo "ALL BUILT: $builds builds"
