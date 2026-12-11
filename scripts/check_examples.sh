#!/bin/sh
# Check the example sketches: what they include and that they turn an
# entropy source on.
#
#   scripts/check_examples.sh [directory]   default: examples/
#   scripts/check_examples.sh --self-test   check that every kind of fault
#                                           below is noticed
#
# For every sketch folder of the directory:
#
#   1. The sketch is <folder>/<folder>.ino, the name the Arduino IDE asks
#      for.
#
#   2. Nothing is included from outside the package. An #include names
#        - a file of the sketch folder, or
#        - a public header of the library, one of the "headers" of
#          library.json, or
#        - a header that is not the library's: one of the ESP32 core or of
#          the toolchain.
#      A path that leaves the folder, a path of the repository (test/,
#      scripts/) and a header of src/ that is not public are faults. The
#      internal headers of mlkem-native do compile from a sketch, because
#      src/ is in the include path, but they are not the API.
#      That a header of the third kind exists is not checked here:
#      test/package/run.sh compiles every example from the installed ZIP,
#      with no other library installed.
#
#   3. A sketch that makes the library draw random numbers, that is, one
#      that generates a key pair or encapsulates, turns an entropy source on
#      in the first statement of setup(), before anything else can run:
#        bootloader_random_enable();
#        WiFi.mode(WIFI_STA);   also WIFI_AP and WIFI_AP_STA
#        WiFi.begin(...);  WiFi.softAP(...);
#        btStart();
#      The library turns nothing on by itself, and without one of these the
#      hardware generator of the ESP32 gives numbers that are not random.
#      The call is looked for in every source file of the folder, comments
#      included: a sketch that only mentions it is asked for the entropy
#      source too.
#
# Needs a POSIX shell, awk, grep, sed and find.
#
# SPDX-License-Identifier: Apache-2.0

set -eu

LC_ALL=C
export LC_ALL

root=$(cd "$(dirname "$0")/.." && pwd)

# Calls that draw random numbers: the classes, the C API of the port and of
# mlkem-native, and the generator of the ESP32 itself. The calls that take
# the randomness as an argument have other names (generateKeypairFromSeed,
# ..._keypair_from_seed, ..._keypair_derand, ..._enc_derand).
draws='(generateKeypair|generateAndSave|encapsulate|_keypair|_enc|esp_fill_random|esp_random)[[:space:]]*\('

# What the first statement of setup() may be.
entropy='^(bootloader_random_enable\(\)|WiFi\.mode\((WIFI_STA|WIFI_AP|WIFI_AP_STA)\)|WiFi\.(begin|softAP)\(.*\)|btStart\(\));'

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

problems=0
problem() {               # <place> <text>
  echo "$1: $2"
  problems=$((problems + 1))
}

# The public headers, one per line.
sed -n 's/^ *"headers": *\[\(.*\)\].*/\1/p' "$root/library.json" |
  tr -d '" ' | tr ',' '\n' > "$work/public"
[ -s "$work/public" ] || {
  echo "FAILED: library.json has no \"headers\" on one line" >&2
  exit 1
}
while IFS= read -r header; do
  [ -f "$root/src/$header" ] || {
    echo "FAILED: library.json lists $header, which is not in src/" >&2
    exit 1
  }
done < "$work/public"

# Print "line|kind|path" for every #include of a file. kind is quoted, angle
# or other, the last for anything that is not a plain name.
list_includes() {         # <file>
  awk '
    /^[ \t]*#[ \t]*include/ {
      rest = $0
      sub(/^[ \t]*#[ \t]*include[ \t]*/, "", rest)
      path = rest
      if (rest ~ /^"[^"]*"/) {
        kind = "quoted"; sub(/^"/, "", path); sub(/".*$/, "", path)
      } else if (rest ~ /^<[^>]*>/) {
        kind = "angle"; sub(/^</, "", path); sub(/>.*$/, "", path)
      } else {
        kind = "other"
      }
      print NR "|" kind "|" path
    }' "$1"
}

# Print "line|text" for the first statement of setup(), comments left out.
# Nothing if the file has no setup().
first_statement() {       # <file>
  awk '
    # Remove the comments of a line. "block" says, before and after, whether
    # the line is inside a /* */ comment.
    function code(text,    out, a, b) {
      out = ""
      while (text != "") {
        if (block) {
          a = index(text, "*/")
          if (a == 0) { return out }
          text = substr(text, a + 2); block = 0
          continue
        }
        a = index(text, "/*"); b = index(text, "//")
        if (b > 0 && (a == 0 || b < a)) { return out substr(text, 1, b - 1) }
        if (a == 0) { return out text }
        out = out substr(text, 1, a - 1) " "
        text = substr(text, a + 2); block = 1
      }
      return out
    }
    BEGIN { state = 0; block = 0 }
    {
      text = code($0)
      if (state == 0) {
        if (text !~ /^[ \t]*void[ \t]+setup[ \t]*\([ \t]*(void)?[ \t]*\)/) {
          next
        }
        sub(/^[ \t]*void[ \t]+setup[ \t]*\([ \t]*(void)?[ \t]*\)/, "", text)
        state = 1
      }
      if (state == 1) {
        a = index(text, "{")
        if (a == 0) {
          # Something else before the brace: a declaration, not setup().
          if (text ~ /[^ \t]/) { state = 0 }
          next
        }
        text = substr(text, a + 1); state = 2
      }
      gsub(/^[ \t]+|[ \t]+$/, "", text)
      if (text != "") { print NR "|" text; exit }
    }' "$1"
}

check_include() {         # <file> <place> <kind> <path>
  if [ "$3" = other ]; then
    problem "$2" "cannot tell what '#include $4' includes"
    return
  fi
  case "/$4/" in
    //*)
      problem "$2" "includes an absolute path: $4"
      return ;;
    */../*)
      problem "$2" "includes a file from outside the sketch folder: $4"
      return ;;
  esac
  # The compiler looks next to the file first, for the quoted form only.
  if [ "$3" = quoted ] && [ -f "$(dirname "$1")/$4" ]; then
    return
  fi
  case $4 in
    src/* | upstream/* | test/* | scripts/* | tmp/*)
      problem "$2" "includes a path of the repository: $4"
      return ;;
  esac
  if [ -f "$root/src/$4" ] && ! grep -q -x -F -e "$4" "$work/public"; then
    problem "$2" "includes an internal header of the library: $4"
  fi
}

check_sketch() {          # <folder> <name shown>
  name=$(basename "$1")
  ino="$1/$name.ino"
  if [ ! -f "$ino" ]; then
    problem "$2" "has no sketch named $name.ino"
    return
  fi

  find "$1" -type f \( -name '*.ino' -o -name '*.h' -o -name '*.hpp' \
    -o -name '*.c' -o -name '*.cpp' -o -name '*.inc' \) | sort > "$work/sources"

  draws_random=no
  while IFS= read -r file; do
    shown="$2${file#"$1"}"
    list_includes "$file" > "$work/includes"
    while IFS='|' read -r line kind path; do
      includes=$((includes + 1))
      check_include "$file" "$shown:$line" "$kind" "$path"
    done < "$work/includes"
    if grep -q -E -e "$draws" "$file"; then
      draws_random=yes
    fi
  done < "$work/sources"

  [ "$draws_random" = yes ] || return 0
  drawing=$((drawing + 1))
  first=$(first_statement "$ino")
  if [ -z "$first" ]; then
    problem "$2/$name.ino" "draws random numbers and has no setup()"
  elif ! printf '%s\n' "${first#*|}" | grep -q -E -e "$entropy"; then
    problem "$2/$name.ino:${first%%|*}" \
      "draws random numbers, and the first statement of setup() does not turn an entropy source on: ${first#*|}"
  fi
}

check_directory() {       # <directory>
  sketches=0
  includes=0
  drawing=0
  for folder in "$1"/*/; do
    [ -d "$folder" ] || continue
    folder=${folder%/}
    sketches=$((sketches + 1))
    check_sketch "$folder" "$(basename "$1")/$(basename "$folder")"
  done
  if [ "$sketches" -eq 0 ]; then
    problem "$1" "holds no sketch"
  fi
  echo "$sketches sketches, $includes includes, $drawing of the sketches draw random numbers: $problems problems"
  [ "$problems" -eq 0 ]
}

# --- Self-test: one sketch per kind of fault, and the text expected ---

self_test() {
  cases="$work/cases"
  failed=0

  # Write the sketch <case>/examples/sketch/sketch.ino: the include lines
  # given, and a setup() with the body given.
  sketch() {              # <case> <include lines> <body of setup()>
    mkdir -p "$cases/$1/examples/sketch"
    printf '%s\n\nvoid setup() {\n%s\n}\n\nvoid loop() {}\n' "$2" "$3" \
      > "$cases/$1/examples/sketch/sketch.ino"
  }

  # Check the case, and compare with what is expected: "ok", or the text of
  # the one problem.
  expect() {              # <case> <ok | text>
    if "$0" "$cases/$1/examples" > "$work/output" 2>&1; then
      result=ok
    else
      result=$(grep -c '^examples/' "$work/output" || true)
    fi
    if [ "$2" = ok ]; then
      [ "$result" = ok ] && return 0
    elif [ "$result" = 1 ] && grep -q -x -F -e "$2" "$work/output"; then
      return 0
    fi
    echo "[FAIL] $1: expected: $2"
    sed 's/^/         /' "$work/output"
    failed=$((failed + 1))
  }

  use='#include <MLKEM768.h>'
  key='  MLKEM768::generateKeypair(pk, sk);'
  on='  bootloader_random_enable();'

  sketch good "$use" "$on
$key"
  expect good ok

  sketch comment-first "$use" "  // The entropy source, before anything else.
  /* Two
   * more lines. */
$on
$key"
  expect comment-first ok

  sketch brace-below "$use" "$on
$key"
  sed -i 's/^void setup() {$/void setup()\n{/' "$cases/brace-below/examples/sketch/sketch.ino"
  expect brace-below ok

  sketch wifi "$use
#include <WiFi.h>" "  WiFi.mode(WIFI_STA);
$key"
  expect wifi ok

  sketch no-draw "$use
#include \"freertos/FreeRTOS.h\"" "  Serial.begin(115200);
  MLKEM768::decapsulate(ss, ct, sizeof(ct), sk, sizeof(sk));
  MLKEM768::generateKeypairFromSeed(pk, sk, seed, sizeof(seed));"
  expect no-draw ok

  sketch local "$use
#include \"helper.h\"" "$on
$key"
  : > "$cases/local/examples/sketch/helper.h"
  expect local ok

  sketch other-name "$use" "$on"
  mv "$cases/other-name/examples/sketch/sketch.ino" \
    "$cases/other-name/examples/sketch/main.ino"
  expect other-name "examples/sketch: has no sketch named sketch.ino"

  sketch outside "#include \"../../test/host/port_api.h\"" "$on"
  expect outside \
    "examples/sketch/sketch.ino:1: includes a file from outside the sketch folder: ../../test/host/port_api.h"

  sketch absolute "#include \"/usr/include/stdio.h\"" "$on"
  expect absolute \
    "examples/sketch/sketch.ino:1: includes an absolute path: /usr/include/stdio.h"

  sketch repository "#include <test/host/port_api.h>" "$on"
  expect repository \
    "examples/sketch/sketch.ino:1: includes a path of the repository: test/host/port_api.h"

  sketch internal "$use
#include <mlkem-native/params.h>" "$on"
  expect internal \
    "examples/sketch/sketch.ino:2: includes an internal header of the library: mlkem-native/params.h"

  sketch internal-quoted "#include \"mlkem-native/fips202/fips202.h\"" "$on"
  expect internal-quoted \
    "examples/sketch/sketch.ino:1: includes an internal header of the library: mlkem-native/fips202/fips202.h"

  sketch internal-helper "$use
#include \"helper.h\"" "$on"
  echo '  #  include <mlkem-native/kem.h>' > "$cases/internal-helper/examples/sketch/helper.h"
  expect internal-helper \
    "examples/sketch/helper.h:1: includes an internal header of the library: mlkem-native/kem.h"

  sketch macro "#include HEADER" "$on"
  expect macro \
    "examples/sketch/sketch.ino:1: cannot tell what '#include HEADER' includes"

  sketch no-entropy "$use" "  Serial.begin(115200);
$key"
  expect no-entropy \
    "examples/sketch/sketch.ino:4: draws random numbers, and the first statement of setup() does not turn an entropy source on: Serial.begin(115200);"

  sketch late "$use" "  Serial.begin(115200);
$on
$key"
  expect late \
    "examples/sketch/sketch.ino:4: draws random numbers, and the first statement of setup() does not turn an entropy source on: Serial.begin(115200);"

  sketch commented-out "$use" "  // bootloader_random_enable();
  /* bootloader_random_enable(); */ delay(10);
$key"
  expect commented-out \
    "examples/sketch/sketch.ino:5: draws random numbers, and the first statement of setup() does not turn an entropy source on: delay(10);"

  sketch wifi-off "$use" "  WiFi.mode(WIFI_OFF);
  MLKEM768::encapsulate(ct, ss, pk, sizeof(pk));"
  expect wifi-off \
    "examples/sketch/sketch.ino:4: draws random numbers, and the first statement of setup() does not turn an entropy source on: WiFi.mode(WIFI_OFF);"

  sketch c-api "#include <mlkem_esp32.h>" "  mlkem_esp32_512_keypair(pk, sk);"
  expect c-api \
    "examples/sketch/sketch.ino:4: draws random numbers, and the first statement of setup() does not turn an entropy source on: mlkem_esp32_512_keypair(pk, sk);"

  sketch helper-draws "$use
#include \"helper.h\"" "  Serial.begin(115200);
  makeKey();"
  : > "$cases/helper-draws/examples/sketch/helper.h"
  echo 'bool makeKey() { return MLKEM768_NVS::generateAndSave ("ns", pk, sk); }' \
    > "$cases/helper-draws/examples/sketch/helper.cpp"
  expect helper-draws \
    "examples/sketch/sketch.ino:5: draws random numbers, and the first statement of setup() does not turn an entropy source on: Serial.begin(115200);"

  sketch no-setup "$use" "$on"
  printf '%s\n\nvoid setup();\n\nvoid loop() { esp_fill_random(b, 4); }\n' "$use" \
    > "$cases/no-setup/examples/sketch/sketch.ino"
  expect no-setup \
    "examples/sketch/sketch.ino: draws random numbers and has no setup()"

  mkdir -p "$cases/empty/examples"
  if "$0" "$cases/empty/examples" > "$work/output" 2>&1; then
    echo "[FAIL] empty: a directory with no sketch passes"
    failed=$((failed + 1))
  fi

  total=$(find "$cases" -mindepth 1 -maxdepth 1 -type d | wc -l)
  if [ "$failed" -ne 0 ]; then
    echo "SELF-TEST FAILED: $failed of $total cases"
    exit 1
  fi
  echo "SELF-TEST PASSED: $total cases"
}

case ${1:-} in
  --self-test)
    self_test ;;
  -*)
    echo "usage: $0 [directory | --self-test]" >&2
    exit 2 ;;
  *)
    directory=${1:-$root/examples}
    [ -d "$directory" ] || {
      echo "FAILED: $directory is not a directory" >&2
      exit 1
    }
    check_directory "$(cd "$directory" && pwd)" ;;
esac
