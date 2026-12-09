#!/usr/bin/env python3
"""Judge one "arduino-cli compile --json" of the package test.

    compile_result.py <result.json> <installed library>

The build must have succeeded; the mlkem library it used must be the copy at
<installed library>, and no other library of the sketchbook may be in it;
and the compiler must not have warned about a file outside the Arduino
packages, that is, about the sketch or the library.

Prints one line that says what was built, or what is wrong. Exit status 0
or 1.

SPDX-License-Identifier: Apache-2.0
"""

import json
import os
import re
import sys

# A compiler warning in a file of the core or of ESP-IDF, which are
# installed under <data directory>/packages/.
FOREIGN = re.compile(r"^[^:]*/packages/[^:]*:\d+:\d+: warning:")


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    installed = os.path.realpath(sys.argv[2])
    try:
        with open(sys.argv[1], encoding="utf-8") as file:
            result = json.load(file)
    except (OSError, ValueError) as error:
        print(f"no result to read: {error}")
        return 1

    errors = result.get("compiler_err", "")
    if not result.get("success"):
        print("the build failed")
        print(errors[-4000:])
        return 1

    builder = result.get("builder_result", {})
    libraries = builder.get("used_libraries", [])
    ours = [lib for lib in libraries if lib.get("name") == "mlkem"]
    if len(ours) != 1:
        print(f"the build used {len(ours)} libraries named mlkem")
        return 1
    used = os.path.realpath(ours[0].get("install_dir", ""))
    if used != installed:
        print(f"the build used the library at {used}, not the installed copy")
        return 1
    others = [lib.get("install_dir", "?") for lib in libraries
              if lib.get("location") == "user" and lib is not ours[0]]
    if others:
        print(f"the build used other libraries of the sketchbook: {others}")
        return 1

    warnings = [line for line in errors.splitlines()
                if "warning:" in line and not FOREIGN.match(line)]
    if warnings:
        print(f"{len(warnings)} warnings")
        print("\n".join(warnings[:20]))
        return 1

    sizes = {section.get("name"): section.get("size")
             for section in builder.get("executable_sections_size", [])}
    platform = builder.get("build_platform", {})
    print(f"program {sizes.get('text', '?')} bytes, "
          f"{platform.get('id', '?')} {platform.get('version', '?')}, "
          f"mlkem {ours[0].get('version', '?')}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
