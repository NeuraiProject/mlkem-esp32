#!/bin/sh
# Check the scripts of the repository themselves.
#
#   scripts/lint.sh
#
#   1. Every shell script starts with "#!/bin/sh", can be executed, and
#      passes the syntax check of the shell (sh -n).
#   2. shellcheck finds nothing in them, not even a note. Where a script
#      does on purpose what shellcheck warns about, the line above says so
#      with a "shellcheck disable" comment.
#   3. Every Python file compiles.
#
# The scripts are the *.sh and *.py files a commit made now would hold:
# the tracked ones and the new ones that git does not ignore.
#
# Step 2 needs shellcheck. Without it the step is announced as NOT EXECUTED
# and the rest still counts; with MLKEM_REQUIRE_SHELLCHECK=1, as in CI, that
# is a failure. SHELLCHECK and PYTHON name the two programs.
#
# SPDX-License-Identifier: Apache-2.0

set -eu

LC_ALL=C
export LC_ALL

root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
shellcheck=${SHELLCHECK:-shellcheck}
python=${PYTHON:-python3}

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

if git rev-parse --is-inside-work-tree > /dev/null 2>&1; then
  git ls-files --cached --others --exclude-standard | sort -u > "$work/listed"
  git ls-files --deleted | sort -u > "$work/deleted"
  comm -23 "$work/listed" "$work/deleted" > "$work/files"
else
  find . -type f | sed 's|^\./||' | sort > "$work/files"
fi
grep '\.sh$' "$work/files" > "$work/shell" || true
grep '\.py$' "$work/files" > "$work/python" || true
[ -s "$work/shell" ] && [ -s "$work/python" ] || {
  echo "FAILED: lint: no shell scripts or no Python files found in $root" >&2
  exit 1
}

problems=0
problem() {
  echo "$1"
  problems=$((problems + 1))
}

while IFS= read -r script; do
  [ "$(sed -n 1p "$script")" = "#!/bin/sh" ] || problem "$script: does not start with #!/bin/sh"
  [ -x "$script" ] || problem "$script: cannot be executed (chmod +x)"
  sh -n "$script" || problem "$script: the shell does not accept it"
done < "$work/shell"
echo "$(wc -l < "$work/shell") shell scripts: first line, permission and syntax"

executed=yes
if command -v "$shellcheck" > /dev/null 2>&1; then
  # shellcheck disable=SC2046  # the names of the scripts have no spaces
  "$shellcheck" $(cat "$work/shell") || problem "shellcheck: see above"
  echo "$("$shellcheck" --version | sed -n 's/^version: /shellcheck /p'): nothing found"
elif [ "${MLKEM_REQUIRE_SHELLCHECK:-0}" != 0 ]; then
  problem "shellcheck is required here (MLKEM_REQUIRE_SHELLCHECK) and is not installed"
else
  echo "[NOT EXECUTED] shellcheck is not installed here: the shell scripts were checked for syntax only."
  executed=no
fi

# Compiled in memory: nothing is written next to the files.
# shellcheck disable=SC2046
"$python" -B -c '
import sys
bad = 0
for name in sys.argv[1:]:
    try:
        with open(name, "rb") as file:
            compile(file.read(), name, "exec")
    except SyntaxError as error:
        print(f"{name}:{error.lineno}: {error.msg}")
        bad += 1
sys.exit(1 if bad else 0)
' $(cat "$work/python") || problem "Python: see above"
echo "$(wc -l < "$work/python") Python files: they compile"

if [ "$problems" -ne 0 ]; then
  echo "FAILED: lint: $problems problems" >&2
  exit 1
fi
if [ "$executed" = yes ]; then
  echo "LINT PASSED"
else
  echo "LINT PASSED, except shellcheck, which was NOT EXECUTED"
fi
