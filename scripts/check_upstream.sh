#!/bin/sh
# Check that the vendored mlkem-native code and tests are untouched.
#
#   scripts/check_upstream.sh            every vendored file still has the hash
#                                        recorded in upstream/UPSTREAM.sha256; src/ holds
#                                        nothing but those files and the
#                                        port's own; test/upstream/ holds
#                                        nothing but vendored files
#   scripts/check_upstream.sh --online   also fetch the recorded commit from
#                                        GitHub and compare with the real files
#
# SPDX-License-Identifier: Apache-2.0

set -eu

url=https://github.com/pq-code-package/mlkem-native
root=$(cd "$(dirname "$0")/.." && pwd)
manifest="$root/upstream/UPSTREAM.sha256"
commit=$(sed -n 's/^# commit: //p' "$manifest")
status=0

# Files in src/ that belong to the port, not to upstream.
port_files="
src/mlkem_native.h
src/mlkem_native_config.h
src/mlkem512_build.c
src/mlkem1024_build.c
src/mlkem_native_all.h
src/mlkem_esp32.h
src/mlkem_esp32.c
src/esp32/mlkem_esp32_rng.c
src/esp32/mlkem_esp32_alloc.c
src/MLKEM.h
src/MLKEM512.h
src/MLKEM768.h
src/MLKEM1024.h
src/MLKEM_NVS.h
src/MLKEM512_NVS.h
src/MLKEM768_NVS.h
src/MLKEM1024_NVS.h
"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

up=""
if [ "${1:-}" = "--online" ]; then
  up="$work/upstream"
  git init -q "$up"
  git -C "$up" fetch -q --depth 1 "$url" "$commit"
  git -C "$up" checkout -q FETCH_HEAD
fi

grep -v '^#' "$manifest" > "$work/files"
while read -r hash local upstream; do
  if [ ! -f "$root/$local" ]; then
    echo "MISSING   $local"
    status=1
  elif [ "$(sha256sum "$root/$local" | cut -d' ' -f1)" != "$hash" ]; then
    echo "MODIFIED  $local"
    status=1
  elif [ -n "$up" ] &&
    [ "$(sha256sum "$up/$upstream" | cut -d' ' -f1)" != "$hash" ]; then
    echo "DIFFERS FROM UPSTREAM  $local ($upstream at $commit)"
    status=1
  fi
done < "$work/files"

for f in $(cd "$root" && find src test/upstream -type f | sort); do
  grep -q "  $f  " "$work/files" && continue
  echo "$port_files" | grep -qx "$f" && continue
  echo "UNLISTED  $f (neither vendored nor a known port file)"
  status=1
done

count=$(grep -vc '^#' "$manifest")
if [ $status -eq 0 ]; then
  echo "vendored code matches mlkem-native $commit ($count files${up:+, checked against GitHub})"
fi
exit $status
