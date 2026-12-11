#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""
Generate the data of mlkem-native's known-answer test (KAT) as a C header,
for the self-test sketch examples/mlkem_test_vectors.

mlkem-native's KAT is the program test/src/gen_KAT.c. It runs 100 key
generations, encapsulations and decapsulations with randomness that it
derives from a fixed seed, prints every key, ciphertext and shared secret,
and the SHA-256 of all that text must be the kat-sha256 that META.yml
publishes for the parameter set.

The sketch follows the same procedure through the API of this library. It
cannot take the randomness the way gen_KAT.c does, with the SHAKE-256 of the
core, which the library does not export. This script computes it instead:

  coins = SHAKE-256(seed, 96)
  100 times:
    coins = SHAKE-256(coins, 96)
    coins[0:64]   seed of the key generation (d || z)
    coins[64:96]  randomness of the encapsulation (m)

and writes the 100 values of coins, which are the same for the three
parameter sets, with the three hashes of META.yml.

The seed and the number of iterations are read from the vendored gen_KAT.c,
and the hashes from the vendored META.yml: nothing is typed in here. That
the procedure above is the one of gen_KAT.c is what the host tests check:
they compare the text the sketch's routine produces from this header, byte
by byte, with the output of gen_KAT.c itself (test/host/run.sh).

Usage:
  scripts/gen_kat_header.py            write the header
  scripts/gen_kat_header.py --check    do not write: fail if it is out of date
  scripts/gen_kat_header.py --out FILE another place for the header
"""

import argparse
import hashlib
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
GEN_KAT = ROOT / "test" / "upstream" / "test" / "src" / "gen_KAT.c"
META = ROOT / "test" / "upstream" / "META.yml"
MANIFEST = ROOT / "upstream" / "UPSTREAM.sha256"
DEFAULT_OUT = ROOT / "examples" / "mlkem_test_vectors" / "kat_data.h"

LEVELS = (512, 768, 1024)
COINS_BYTES = 96  # 3 * MLKEM_SYMBYTES in gen_KAT.c


class SourceError(Exception):
    """A vendored file does not have what this script reads from it."""


def read_gen_kat(text: str):
    """The seed and the number of iterations of gen_KAT.c."""
    iterations = re.findall(r"^#define NTESTS_KAT (\d+)$", text, re.M)
    if len(iterations) != 1:
        raise SourceError("gen_KAT.c: no single definition of NTESTS_KAT")
    seeds = re.findall(r"const uint8_t seed\[(\d+)\] = \{([^}]*)\};", text)
    if len(seeds) != 1:
        raise SourceError("gen_KAT.c: no single definition of the seed")
    size, body = seeds[0]
    values = [item.strip() for item in body.split(",") if item.strip()]
    if not all(re.fullmatch(r"\d+", value) for value in values):
        raise SourceError("gen_KAT.c: the seed is not a list of decimal numbers")
    seed = [int(value) for value in values]
    if len(seed) != int(size) or any(value > 255 for value in seed):
        raise SourceError(f"gen_KAT.c: the seed does not have {size} bytes")
    # What the procedure of this script assumes about the rest of the file.
    for needed in ("uint8_t coins[3 * MLKEM_SYMBYTES];",
                   "mlk_shake256(coins, sizeof(coins), seed, sizeof(seed));",
                   "mlk_shake256(next_coins, sizeof(next_coins), coins, sizeof(coins));",
                   "mlk_kem_keypair_derand(pk, sk, coins)",
                   "mlk_kem_enc_derand(ct, ss1, pk, coins + 2 * MLKEM_SYMBYTES)"):
        if needed not in text:
            raise SourceError(f"gen_KAT.c no longer has the line: {needed}")
    return bytes(seed), int(iterations[0])


def read_meta(text: str) -> dict:
    """kat-sha256 of each parameter set in META.yml."""
    hashes, name = {}, None
    for line in text.splitlines():
        words = line.split()
        if words[:2] == ["-", "name:"] and len(words) == 3:
            name = words[2]
        elif words[:1] == ["kat-sha256:"] and len(words) == 2:
            if name in hashes:
                raise SourceError(f"META.yml: two kat-sha256 for {name}")
            hashes[name] = words[1]
    result = {}
    for level in LEVELS:
        digest = hashes.get(f"ML-KEM-{level}", "")
        if not re.fullmatch(r"[0-9a-f]{64}", digest):
            raise SourceError(f"META.yml: no kat-sha256 for ML-KEM-{level}")
        result[level] = bytes.fromhex(digest)
    return result


def read_manifest(text: str):
    """The mlkem-native revision recorded in UPSTREAM.sha256."""
    ref = re.findall(r"^# ref: (\S+)$", text, re.M)
    commit = re.findall(r"^# commit: ([0-9a-f]{40})$", text, re.M)
    if len(ref) != 1 or len(commit) != 1:
        raise SourceError("UPSTREAM.sha256: no ref and commit")
    return ref[0], commit[0]


def coins_of(seed: bytes, iterations: int):
    coins = hashlib.shake_256(seed).digest(COINS_BYTES)
    out = []
    for _ in range(iterations):
        coins = hashlib.shake_256(coins).digest(COINS_BYTES)
        out.append(coins)
    return out


def c_bytes(data: bytes, indent: str, per_line: int = 12) -> str:
    lines = []
    for start in range(0, len(data), per_line):
        chunk = data[start:start + per_line]
        lines.append(indent + ", ".join(f"0x{byte:02x}" for byte in chunk) + ",")
    return "\n".join(lines)


def render() -> str:
    seed, iterations = read_gen_kat(GEN_KAT.read_text())
    hashes = read_meta(META.read_text())
    ref, commit = read_manifest(MANIFEST.read_text())
    coins = coins_of(seed, iterations)
    out = [
        "/*",
        " * Data of mlkem-native's known-answer test (KAT) -- GENERATED, do not edit.",
        " *",
        " * Generator: scripts/gen_kat_header.py",
        f" * Source:    mlkem-native {ref}, commit {commit}",
        " *            test/src/gen_KAT.c  the seed and the number of iterations",
        " *            META.yml            the SHA-256 of the output, by parameter set",
        " *",
        " * kat_coins holds the randomness of each iteration of gen_KAT.c, which that",
        " * program derives from its seed with SHAKE-256: 64 bytes for the key",
        " * generation (d || z) and 32 bytes for the encapsulation (m). It is the same",
        " * for the three parameter sets.",
        " *",
        " * kat_sha256_<level> is the SHA-256 of everything gen_KAT.c prints for that",
        " * parameter set, as mlkem-native publishes it in META.yml.",
        " */",
        "",
        "#ifndef KAT_DATA_H",
        "#define KAT_DATA_H",
        "",
        "#include <stdint.h>",
        "",
        f"#define KAT_ITERATIONS {iterations}",
        f"#define KAT_COINS_BYTES {COINS_BYTES}",
        "",
        "static const uint8_t kat_coins[KAT_ITERATIONS][KAT_COINS_BYTES] = {",
    ]
    for index, value in enumerate(coins):
        out += [f"  {{ /* {index} */", c_bytes(value, "    "), "  },"]
    out.append("};")
    for level in LEVELS:
        out += ["",
                f"/* ML-KEM-{level}: {hashes[level].hex()} */",
                f"static const uint8_t kat_sha256_{level}[32] = {{",
                c_bytes(hashes[level], "  "),
                "};"]
    out += ["", "#endif /* KAT_DATA_H */", ""]
    return "\n".join(out)


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT,
                        help=f"header to write (default: {DEFAULT_OUT.relative_to(ROOT)})")
    parser.add_argument("--check", action="store_true",
                        help="do not write: fail if the header is out of date")
    args = parser.parse_args()
    try:
        text = render()
    except (SourceError, OSError) as error:
        print(f"FAILED: {error}", file=sys.stderr)
        return 1
    if args.check:
        if not args.out.exists() or args.out.read_text() != text:
            print(f"FAILED: {args.out} is not what the generator writes now",
                  file=sys.stderr)
            return 1
        print(f"{args.out} is up to date")
        return 0
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(text)
    print(f"wrote {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
