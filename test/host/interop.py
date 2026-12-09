#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""
Interoperability with an independent implementation of ML-KEM.

The other side is kyber-py, written in pure Python from FIPS 203 and sharing
no code with mlkem-native. It is taken from the wheel pinned in
scripts/pinned.py, by version and SHA-256, and imported straight from that
file: nothing is installed. The library is reached through
test/host/interop_tool, which run.sh builds from interop_tool.cpp.

For ML-KEM-512, 768 and 1024, with fresh random material in every round:

  here -> there   a key pair made by the library; kyber-py encapsulates to
                  its public key; the library decapsulates the same secret
  there -> here   a key pair made by kyber-py; the library encapsulates;
                  kyber-py decapsulates the same secret. The library also
                  accepts both keys in its checks and finds the public key
                  inside the secret one
  same bytes      from one seed, both make the same key pair; from one
                  public key and one m, both make the same ciphertext and
                  secret
  rejection       for a ciphertext with one bit changed, both give the same
                  secret, which is not the sender's: the implicit rejection
                  of FIPS 203, which depends on the z inside the secret key
  refusal         a public key with a coefficient out of range is refused by
                  both

Usage:
  test/host/interop.py --tool <path to interop_tool> [--rounds N]

Exits with 0 if everything agrees.
"""

import argparse
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "scripts"))

import pinned  # noqa: E402  (after the path is set)

SIZES = {512: (800, 1632, 768), 768: (1184, 2400, 1088),
         1024: (1568, 3168, 1568)}


class Tool:
    """The library, one request per line."""

    def __init__(self, path):
        self.process = subprocess.Popen(
            [path], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)

    def ask(self, op, level, *args):
        words = [op, str(level)] + [a.hex() if a else "-" for a in args]
        self.process.stdin.write(" ".join(words) + "\n")
        self.process.stdin.flush()
        answer = self.process.stdout.readline().split()
        if not answer:
            raise RuntimeError(f"interop_tool stopped at: {op} {level}")
        if answer[0] == "error":
            return int(answer[1]), ()
        return 0, tuple(b"" if word == "-" else bytes.fromhex(word)
                        for word in answer[1:])

    def close(self):
        self.process.stdin.close()
        return self.process.wait()


class Checks:
    def __init__(self):
        self.done = 0
        self.failed = 0

    def expect(self, ok, what, **material):
        self.done += 1
        if not ok:
            self.failed += 1
            print(f"  [FAIL] {what}")
            for name, value in material.items():
                print(f"         {name} = {value.hex()}")


def flip(data: bytes, position: int) -> bytes:
    changed = bytearray(data)
    changed[position] ^= 0x04
    return bytes(changed)


def level_rounds(tool, other, level, rounds, checks):
    pk_size, sk_size, ct_size = SIZES[level]
    name = f"ML-KEM-{level}"
    for number in range(rounds):
        # here -> there
        ret, keys = tool.ask("keygen", level)
        checks.expect(ret == 0 and len(keys) == 2, f"{name}: keygen here")
        if ret != 0 or len(keys) != 2:
            return
        pk, sk = keys
        checks.expect(len(pk) == pk_size and len(sk) == sk_size,
                      f"{name}: key sizes")
        secret, ct = other.encaps(pk)
        checks.expect(len(ct) == ct_size, f"{name}: ciphertext size there")
        ret, out = tool.ask("decaps", level, sk, ct)
        checks.expect(ret == 0 and out == (secret,),
                      f"{name}: keys here, encapsulated there, "
                      "decapsulated here", pk=pk, sk=sk, ct=ct)

        # there -> here
        ek, dk = other.keygen()
        ret, out = tool.ask("encaps", level, ek)
        checks.expect(ret == 0 and len(out) == 2, f"{name}: encaps here",
                      ek=ek)
        if ret != 0 or len(out) != 2:
            return
        ct, secret = out
        checks.expect(other.decaps(dk, ct) == secret,
                      f"{name}: keys there, encapsulated here, "
                      "decapsulated there", ek=ek, dk=dk, ct=ct)
        checks.expect(tool.ask("check-pk", level, ek) == (0, ()),
                      f"{name}: the public key made there passes the check",
                      ek=ek)
        checks.expect(tool.ask("check-sk", level, dk) == (0, ()),
                      f"{name}: the secret key made there passes the check",
                      dk=dk)
        checks.expect(tool.ask("pk-from-sk", level, dk) == (0, (ek,)),
                      f"{name}: the public key inside the secret key made "
                      "there", dk=dk)

        # same bytes
        seed = os.urandom(64)
        checks.expect(tool.ask("keygen-seed", level, seed) ==
                      (0, other.key_derive(seed)),
                      f"{name}: the same key pair from a seed", seed=seed)
        m = os.urandom(32)
        there_secret, there_ct = other._encaps_internal(ek, m)
        checks.expect(tool.ask("encaps-with", level, ek, m) ==
                      (0, (there_ct, there_secret)),
                      f"{name}: the same ciphertext and secret from a public "
                      "key and m", ek=ek, m=m)

        # rejection: a different byte of the ciphertext in every round
        damaged = flip(there_ct, (number * 131) % ct_size)
        rejected = other.decaps(dk, damaged)
        checks.expect(rejected != there_secret,
                      f"{name}: a damaged ciphertext gives another secret "
                      "there")
        checks.expect(tool.ask("decaps", level, dk, damaged) ==
                      (0, (rejected,)),
                      f"{name}: the same secret for a damaged ciphertext",
                      dk=dk, ct=damaged)

    # refusal: the first coefficient set to 4095, above q - 1 = 3328
    ek, _ = other.keygen()
    bad = bytes([0xFF, ek[1] | 0x0F]) + ek[2:]
    try:
        other.encaps(bad)
        refused = False
    except ValueError:
        refused = True
    checks.expect(refused, f"{name}: kyber-py refuses a public key with a "
                  "coefficient out of range", ek=bad)
    ret, _ = tool.ask("encaps", level, bad)
    checks.expect(ret == -4, f"{name}: the library refuses it with "
                  f"MLK_ERR_INVALID_PK (returned {ret})", ek=bad)


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--tool", required=True, help="path to interop_tool")
    parser.add_argument("--rounds", type=int, default=25,
                        help="rounds per parameter set (default 25)")
    args = parser.parse_args()

    try:
        wheel = (pinned.fetch("kyber-py") /
                 pinned.SOURCES["kyber-py"]["files"][0])
    except pinned.PinnedError as error:
        print(f"FAILED: {error}", file=sys.stderr)
        return 1
    sys.path.insert(0, str(wheel))
    from kyber_py.ml_kem import ML_KEM_512, ML_KEM_768, ML_KEM_1024
    import kyber_py
    if not str(Path(kyber_py.__file__).resolve()).startswith(str(wheel.resolve())):
        print(f"FAILED: kyber_py was imported from {kyber_py.__file__}, "
              "not from the pinned wheel", file=sys.stderr)
        return 1
    print(f"  kyber-py {pinned.SOURCES['kyber-py']['revision']}, "
          f"from {wheel.name}")

    tool = Tool(args.tool)
    checks = Checks()
    for level, other in ((512, ML_KEM_512), (768, ML_KEM_768),
                         (1024, ML_KEM_1024)):
        before, failed = checks.done, checks.failed
        level_rounds(tool, other, level, args.rounds, checks)
        print(f"  [{'PASS' if checks.failed == failed else 'FAIL'}] "
              f"ML-KEM-{level}: {args.rounds} rounds in both directions, "
              f"{checks.done - before} checks")
    status = tool.close()
    checks.expect(status == 0, f"interop_tool ended with status {status}")

    print(f"{checks.done} checks, {checks.failed} failed")
    print("ALL PASSED" if checks.failed == 0 else "FAILED")
    return 0 if checks.failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
