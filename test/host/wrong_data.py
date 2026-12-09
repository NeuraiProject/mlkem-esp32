#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""
Change one bit of the data of the self-test sketch, in a copy of it.

A self-test that passes proves something only if it fails when its data is
wrong. test/host/run.sh makes copies of examples/mlkem_test_vectors, has
this script change one bit in each, and checks that the self-test built
from each copy fails, and how.

  wrong_data.py <directory of the copy> <what>

  coins    kat_data.h: the first byte of the randomness of the known-answer
           test. Every key of the first iteration changes.
  sha256   kat_data.h: the first byte of the SHA-256 expected for ML-KEM-768.
  secret   acvp_vectors.h: the last digit of the shared secret expected in
           the first decapsulation case whose ciphertext is rejected.
  key      acvp_vectors.h: the last digit of the secret key expected in the
           first key generation case.
"""

import re
import sys
from pathlib import Path


def flip_byte(text: str, pattern: str) -> str:
    """Flip the lowest bit of the 0x.. byte that follows `pattern`."""
    match = re.search(pattern + r"\s*0x([0-9a-f]{2})", text)
    if match is None:
        raise SystemExit(f"nothing matches {pattern!r}")
    value = int(match.group(1), 16) ^ 1
    return text[:match.start(1)] + f"{value:02x}" + text[match.end(1):]


def flip_digit(text: str, pattern: str) -> str:
    """Flip the lowest bit of the hexadecimal digit that `pattern` captures."""
    match = re.search(pattern, text, re.M)
    if match is None:
        raise SystemExit(f"nothing matches {pattern!r}")
    digit = f"{int(match.group(1), 16) ^ 1:X}"
    return text[:match.start(1)] + digit + text[match.end(1):]


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    directory, what = Path(sys.argv[1]), sys.argv[2]
    if what == "coins":
        path = directory / "kat_data.h"
        text = flip_byte(path.read_text(), r"\{ /\* 0 \*/")
    elif what == "sha256":
        path = directory / "kat_data.h"
        text = flip_byte(path.read_text(), r"kat_sha256_768\[32\] = \{")
    elif what == "secret":
        # The shared secret is the last string of the case.
        path = directory / "acvp_vectors.h"
        text = flip_digit(path.read_text(),
                          r"ciphertext rejected[^\n]*\n[^\n]*([0-9A-F])\"\},$")
    elif what == "key":
        # The secret key is the third string of the case, before three NULLs.
        path = directory / "acvp_vectors.h"
        text = flip_digit(path.read_text(),
                          r"keyGen, AFT \*/\n[^\n]*([0-9A-F])\", NULL, NULL, NULL\},$")
    else:
        print(f"unknown: {what}", file=sys.stderr)
        return 2
    path.write_text(text)
    print(f"changed one bit of {path.name}: {what}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
