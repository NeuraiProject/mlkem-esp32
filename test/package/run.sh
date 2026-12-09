#!/bin/sh
# Test of the package: what a user installs, not the repository.
#
#   test/package/run.sh [--out <dir>]
#
#   1. ZIP          Built with scripts/package.sh, the script a release
#                   uses, twice: from another time zone and with another
#                   umask the second time, and the two must be the same file.
#                   SHA256SUMS must be right. The ZIP must hold one folder
#                   with the sources, the examples, the manifests, the
#                   licences and the documents, and nothing else: no test/,
#                   scripts/ or tmp/. Every file in it must be the file of
#                   the repository.
#   2. arduino-cli  Installs the ZIP into an empty sketchbook, which is what
#                   "Add .ZIP Library" of the Arduino IDE does, and compiles
#                   every example from the installed copy for ESP32,
#                   ESP32-S3 and ESP32-C3. Each build must use the installed
#                   library and no other library of a sketchbook, and give
#                   no warning in the library or in the sketch
#                   (--warnings all).
#   3. PlatformIO   Builds the package with "pio pkg pack", which must hold
#                   the same files as the ZIP, installs it in an empty
#                   project and builds mlkem_simple and mlkem_test_vectors
#                   from the installed copy, for ESP32.
#
# Everything is written in <dir>, a temporary directory unless --out names
# one. The sketchbook of the user is not read and not touched.
#
# Needs zip, unzip, tar, python3, arduino-cli with the esp32:esp32 core
# installed (arduino-cli core install esp32:esp32) and PlatformIO.
# ARDUINO_CLI and PIO name the two commands, if they are not arduino-cli and
# pio. MLKEM_FQBNS names the boards of step 2.
#
# SPDX-License-Identifier: Apache-2.0

set -eu

LC_ALL=C
export LC_ALL

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
python=${PYTHON:-python3}
fqbns=${MLKEM_FQBNS:-esp32:esp32:esp32 esp32:esp32:esp32s3 esp32:esp32:esp32c3}

# What the folder of the package holds, in the order of "ls".
expected="CHANGELOG.md LICENSE README.md UPSTREAM.md examples keywords.txt library.json library.properties src"
# Files that must not be lost on the way: the licences, and the data of the
# self-test sketch.
required="LICENSE src/LICENSE.mlkem-native src/MLKEM768.h src/mlkem_esp32.h
examples/mlkem_test_vectors/kat_data.h examples/mlkem_test_vectors/acvp_vectors.h"

step() { printf '\n== %s\n' "$1"; }
fail() {
  echo "FAILED: $1" >&2
  exit 1
}

out=""
while [ $# -gt 0 ]; do
  case $1 in
    --out)
      [ $# -ge 2 ] || fail "--out needs a directory"
      out=$2
      shift 2 ;;
    *)
      echo "usage: $0 [--out <dir>]" >&2
      exit 2 ;;
  esac
done

cli=${ARDUINO_CLI:-arduino-cli}
command -v "$cli" > /dev/null || fail "arduino-cli is needed (ARDUINO_CLI names it)"
if [ -n "${PIO:-}" ]; then
  pio=$PIO
elif command -v pio > /dev/null; then
  pio=pio
elif [ -x "$HOME/.platformio/penv/bin/pio" ]; then
  pio=$HOME/.platformio/penv/bin/pio
else
  fail "PlatformIO is needed: pio is not in the PATH, and PIO does not name it"
fi
for tool in zip unzip tar "$python"; do
  command -v "$tool" > /dev/null || fail "$tool is needed"
done

if [ -z "$out" ]; then
  out=$(mktemp -d)
  trap 'rm -rf "$out"' EXIT
else
  mkdir -p "$out"
  out=$(cd "$out" && pwd)
fi

# --- 1. The ZIP ---

step "ZIP: built twice"
rm -rf "$out/zip" "$out/zip-again" "$out/unzipped"
"$root/scripts/package.sh" "$out/zip"
(umask 077 && TZ=Asia/Tokyo "$root/scripts/package.sh" "$out/zip-again") > /dev/null
zip=$(ls "$out"/zip/*.zip)
cmp "$zip" "$out/zip-again/$(basename "$zip")" ||
  fail "the ZIP is not the same when it is built again"
(cd "$out/zip" && sha256sum -c SHA256SUMS > /dev/null) ||
  fail "SHA256SUMS does not match the ZIP"
version=$(sed -n 's/^version=//p' "$root/library.properties")
[ "$(basename "$zip")" = "mlkem-esp32-$version.zip" ] ||
  fail "the ZIP is not named after version $version: $zip"

step "ZIP: contents"
mkdir "$out/unzipped"
unzip -q "$zip" -d "$out/unzipped"
[ "$(ls -A "$out/unzipped")" = mlkem-esp32 ] ||
  fail "the ZIP does not hold one folder named mlkem-esp32"
package="$out/unzipped/mlkem-esp32"
found=$(ls -A "$package" | tr '\n' ' ')
[ "$found" = "$expected " ] ||
  fail "the package holds: $found
        and it should hold: $expected"
for file in $required; do
  [ -s "$package/$file" ] || fail "the package lacks $file"
done
(cd "$package" && find . -type f | sed 's|^\./||' | sort) > "$out/zip-files"
while IFS= read -r file; do
  cmp -s "$package/$file" "$root/$file" ||
    fail "$file of the package is not the file of the repository"
done < "$out/zip-files"
# Plain files only, readable by everybody and written by their owner.
unzip -Z "$zip" | grep '^[-dl?]' | grep -v '^-rw-r--r--' > "$out/zip-modes" || true
[ ! -s "$out/zip-modes" ] ||
  fail "entries of the ZIP with other permissions: $(head -n 3 "$out/zip-modes")"
echo "$(wc -l < "$out/zip-files") files, each one the file of the repository"

# --- 2. arduino-cli, from the installed ZIP ---

step "arduino-cli: install the ZIP into an empty sketchbook"
"$cli" core list | grep -q '^esp32:esp32 ' ||
  fail "the esp32:esp32 core is not installed: arduino-cli core install esp32:esp32"
sketchbook="$out/sketchbook"
rm -rf "$sketchbook"
mkdir "$sketchbook"
ARDUINO_DIRECTORIES_USER=$sketchbook
ARDUINO_LIBRARY_ENABLE_UNSAFE_INSTALL=true
export ARDUINO_DIRECTORIES_USER ARDUINO_LIBRARY_ENABLE_UNSAFE_INSTALL
"$cli" lib install --zip-path "$zip" > "$out/arduino-install.log" 2>&1 || {
  cat "$out/arduino-install.log"
  fail "arduino-cli could not install the ZIP"
}
[ "$(ls -A "$sketchbook/libraries")" = mlkem ] ||
  fail "the sketchbook holds: $(ls -A "$sketchbook/libraries")"
installed="$sketchbook/libraries/mlkem"
diff -r "$package" "$installed" > "$out/arduino-install.diff" || {
  head -n 10 "$out/arduino-install.diff"
  fail "the installed copy is not what the ZIP holds"
}
echo "installed in $installed"

failures=0
for fqbn in $fqbns; do
  step "arduino-cli: the examples of the installed copy, for $fqbn"
  for sketch in "$installed"/examples/*/; do
    sketch=${sketch%/}
    name=$(basename "$sketch")
    rm -rf "$out/arduino-build"
    "$cli" compile --fqbn "$fqbn" --warnings all --json \
      --build-path "$out/arduino-build" "$sketch" \
      > "$out/arduino-result.json" 2> "$out/arduino-result.err" || true
    if summary=$("$python" "$here/compile_result.py" "$out/arduino-result.json" "$installed"); then
      echo "[ OK ] $name: $summary"
    else
      echo "[FAIL] $name: $summary"
      head -n 20 "$out/arduino-result.err"
      failures=$((failures + 1))
    fi
  done
done
[ "$failures" -eq 0 ] || fail "$failures builds with arduino-cli"

# --- 3. PlatformIO, from the installed package ---

step "PlatformIO: build the package"
rm -rf "$out/pio"
mkdir -p "$out/pio/package" "$out/pio/project"
"$pio" pkg pack "$root" -o "$out/pio/package/" > "$out/pio/pack.log" 2>&1 || {
  cat "$out/pio/pack.log"
  fail "pio pkg pack"
}
tarball=$(ls "$out"/pio/package/*.tar.gz)
tar -tzf "$tarball" | grep -v '/$' | sort > "$out/pio/files"
diff "$out/zip-files" "$out/pio/files" > "$out/pio/files.diff" || {
  cat "$out/pio/files.diff"
  fail "the PlatformIO package does not hold the files of the ZIP (< ZIP, > PlatformIO)"
}
echo "$(basename "$tarball"): the $(wc -l < "$out/pio/files") files of the ZIP"

step "PlatformIO: install it in an empty project"
cat > "$out/pio/project/platformio.ini" << EOF
[env:esp32dev]
platform = espressif32
framework = arduino
board = esp32dev
lib_deps = file://$tarball
build_flags = -Wall -Wextra
EOF
"$pio" pkg install -d "$out/pio/project" > "$out/pio/install.log" 2>&1 || {
  tail -n 20 "$out/pio/install.log"
  fail "pio pkg install"
}
installed="$out/pio/project/.pio/libdeps/esp32dev/mlkem"
[ -d "$installed" ] || fail "PlatformIO did not install the library in $installed"
# PlatformIO adds one file of its own to what it installs.
(cd "$installed" && find . -type f ! -name .piopm | sed 's|^\./||' | sort) > "$out/pio/installed"
diff "$out/pio/files" "$out/pio/installed" > "$out/pio/installed.diff" || {
  cat "$out/pio/installed.diff"
  fail "the installed copy does not hold the files of the package"
}
while IFS= read -r file; do
  # pio pkg pack writes the manifest again, in its own form.
  [ "$file" = library.json ] && continue
  cmp -s "$installed/$file" "$root/$file" ||
    fail "$file of the installed copy is not the file of the repository"
done < "$out/pio/installed"
echo "installed in $installed"

step "PlatformIO: two examples of the installed copy, for esp32dev"
for name in mlkem_simple mlkem_test_vectors; do
  if PLATFORMIO_SRC_DIR="$installed/examples/$name" \
    PLATFORMIO_BUILD_DIR="$out/pio/build-$name" \
    "$pio" run -d "$out/pio/project" > "$out/pio/$name.log" 2>&1; then
    echo "[ OK ] $name: $(sed -n 's/^Flash: .* (used \([0-9]* bytes\).*/program \1/p' "$out/pio/$name.log")"
  else
    echo "[FAIL] $name"
    tail -n 30 "$out/pio/$name.log"
    failures=$((failures + 1))
  fi
  rm -rf "$out/pio/build-$name"
done
[ "$failures" -eq 0 ] || fail "$failures builds with PlatformIO"

printf '\nPACKAGE TEST PASSED\n'
