#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""
Generate a C header with the NIST ACVP test vectors of ML-KEM (FIPS 203).

The vectors are the ones of the official NIST ACVP server repository, at the
commit pinned in scripts/pinned.py and with the hashes of
scripts/pinned.sha256:
  https://github.com/usnistgov/ACVP-Server  gen-val/json-files
    ML-KEM-keyGen-FIPS203/{prompt,expectedResults}.json
    ML-KEM-encapDecap-FIPS203/{prompt,expectedResults}.json
    ML-KEM-encapDecap-FIPS203-tr1/{prompt,expectedResults}.json

How each case is read follows mlkem-native's own ACVP client and program
(test/acvp/acvp_client.py, test/acvp/acvp_mlkem.c):

  keyGen                      seed = d || z -> ek, dk
  encapsulation               ek, m -> c, k
  decapsulation               dk, c -> k; with keyFormat "seed", the key
                              pair is generated from d || z first
  encapsulationKeyCheck       ek -> testPassed
  decapsulationKeyCheck       dk -> testPassed

Every case of the files is emitted and the total must be EXPECTED_CASES. A
group this script does not know is emitted as unsupported, with the reason,
so that the test that runs the header reports its cases as omitted instead
of never seeing them.

With --subset the header carries a part of the cases, small enough for a
sketch to hold in flash: from every group, the first case of each outcome.

  keyGen, encapsulation       the first case
  decapsulation               the first case whose ciphertext is accepted,
                              and the first whose ciphertext is rejected
  key checks                  the first valid key and the first invalid key

The files do not say which ciphertexts are rejected. The script finds out
from the expected shared secret: for a rejected ciphertext c, FIPS 203
(Algorithm 18) returns K = J(z || c) = SHAKE-256(z || c, 32 bytes), where z
is the last 32 bytes of the decapsulation key. A group that has both kinds
of case and gives only one to the subset is an error.

Usage:
  scripts/gen_acvp_vectors.py --out build/acvp_vectors.h
  scripts/gen_acvp_vectors.py --offline --out build/acvp_vectors.h
  scripts/gen_acvp_vectors.py --check --out build/acvp_vectors.h
  scripts/gen_acvp_vectors.py --subset \
      --out examples/mlkem_test_vectors/acvp_vectors.h

The JSON files are downloaded once and checked on every run: see
scripts/pinned.py, which also explains --dir and --offline.
"""

import argparse
import hashlib
import json
import sys
from pathlib import Path

import pinned
import vector_format as fmt

# Cases in the pinned revision, by file. A change of revision that changes
# them must be reviewed, here and in the tables of test/host/vectors.cpp.
EXPECTED = {
    "ML-KEM-keyGen-FIPS203": 75,
    "ML-KEM-encapDecap-FIPS203": 165,
    "ML-KEM-encapDecap-FIPS203-tr1": 261,
}
EXPECTED_CASES = 501


def read_group(file, mode, group, results):
    """One test group of the prompt file with its expected results."""
    tg_id = group["tgId"]
    function = group.get("function", mode)
    key_format = group.get("keyFormat")
    described = f"tgId {tg_id}, {group.get('parameterSet')}, {function}"
    if key_format is not None:
        described += f", keyFormat {key_format}"
    described += f", {group.get('testType')}"
    where = f"{file}, {described}"

    if results["tgId"] != tg_id:
        raise fmt.FormatError(f"{where}: expected results are for tgId "
                              f"{results['tgId']}")
    known = {"tgId", "testType", "parameterSet", "function", "keyFormat",
             "tests"}
    if set(group) - known:
        raise fmt.FormatError(f"{where}: unexpected group fields "
                              f"{sorted(set(group) - known)}")

    level = fmt.PARAMETER_SETS.get(group.get("parameterSet"), 0)
    if mode == "keyGen" and group.get("testType") == "AFT":
        kind = "KEYGEN"
    elif function == "encapsulation" and group.get("testType") == "AFT":
        kind = "ENCAPS"
    elif (function == "decapsulation" and group.get("testType") == "VAL"
          and key_format == "seed"):
        kind = "SEED_DECAPS"
    elif (function == "decapsulation" and group.get("testType") == "VAL"
          and key_format in (None, "expanded")):
        kind = "DECAPS"
    elif (function == "encapsulationKeyCheck"
          and group.get("testType") == "VAL" and key_format is None):
        kind = "CHECK_PK"
    elif (function == "decapsulationKeyCheck"
          and group.get("testType") == "VAL"
          and key_format in (None, "expanded")):
        kind = "CHECK_SK"
    else:
        kind = "UNSUPPORTED"
    reason = None
    if level == 0:
        kind = "UNSUPPORTED"
        reason = f"unknown parameter set {group.get('parameterSet')}"
    elif kind == "UNSUPPORTED":
        reason = "unknown combination of function, test type and key format"
    out = fmt.Group(file, described, level, kind, reason)

    tests, expected = group["tests"], results["tests"]
    if len(tests) != len(expected):
        raise fmt.FormatError(f"{where}: {len(tests)} cases and "
                              f"{len(expected)} expected results")
    for test, result in zip(tests, expected):
        tc_id = test["tcId"]
        at = f"{where}, tcId {tc_id}"
        if result["tcId"] != tc_id:
            raise fmt.FormatError(f"{at}: expected result is for tcId "
                                  f"{result['tcId']}")

        def h(source, key):
            return fmt.hex_field(source[key], f"{at}, {key}")

        if kind == "KEYGEN":
            fmt.take(test, {"tcId", "d", "z"}, (), at)
            fmt.take(result, {"tcId", "ek", "dk"}, (), at)
            case = fmt.Case(tc_id, seed=h(test, "d") + h(test, "z"),
                            pk=h(result, "ek"), sk=h(result, "dk"))
        elif kind == "ENCAPS":
            fmt.take(test, {"tcId", "ek", "m"}, (), at)
            fmt.take(result, {"tcId", "c", "k"}, (), at)
            case = fmt.Case(tc_id, pk=h(test, "ek"), m=h(test, "m"),
                            ct=h(result, "c"), ss=h(result, "k"))
        elif kind == "SEED_DECAPS":
            fmt.take(test, {"tcId", "d", "z", "c"}, (), at)
            fmt.take(result, {"tcId", "k"}, (), at)
            case = fmt.Case(tc_id, seed=h(test, "d") + h(test, "z"),
                            ct=h(test, "c"), ss=h(result, "k"))
        elif kind == "DECAPS":
            fmt.take(test, {"tcId", "dk", "c"}, (), at)
            fmt.take(result, {"tcId", "k"}, (), at)
            case = fmt.Case(tc_id, sk=h(test, "dk"), ct=h(test, "c"),
                            ss=h(result, "k"))
        elif kind in ("CHECK_PK", "CHECK_SK"):
            key = "ek" if kind == "CHECK_PK" else "dk"
            fmt.take(test, {"tcId", key}, (), at)
            fmt.take(result, {"tcId", "testPassed"}, (), at)
            if not isinstance(result["testPassed"], bool):
                raise fmt.FormatError(f"{at}: testPassed is not a boolean")
            field = "pk" if kind == "CHECK_PK" else "sk"
            case = fmt.Case(tc_id, valid=result["testPassed"],
                            **{field: h(test, key)})
        else:
            case = fmt.Case(tc_id)
        out.cases.append(case)
    return out


def read(base: Path):
    groups, versions = [], []
    for file, expected_cases in EXPECTED.items():
        prompt = json.loads((base / file / "prompt.json").read_text())
        results = json.loads((base / file / "expectedResults.json").read_text())
        if prompt.get("algorithm") != "ML-KEM":
            raise fmt.FormatError(f"{file}: algorithm {prompt.get('algorithm')}")
        if (prompt.get("vsId"), prompt.get("mode"), prompt.get("revision")) != \
                (results.get("vsId"), results.get("mode"), results.get("revision")):
            raise fmt.FormatError(f"{file}: prompt and expected results are "
                                  "not of the same vector set")
        if len(prompt["testGroups"]) != len(results["testGroups"]):
            raise fmt.FormatError(f"{file}: prompt and expected results have "
                                  "a different number of groups")
        file_groups = [read_group(file, prompt["mode"], group, result)
                       for group, result in zip(prompt["testGroups"],
                                                results["testGroups"])]
        cases = sum(len(group.cases) for group in file_groups)
        if cases != expected_cases:
            raise fmt.FormatError(f"{file}: {cases} cases, expected "
                                  f"{expected_cases}")
        groups += file_groups
        versions.append(f"{file} vsId={prompt['vsId']}")
    return groups, versions


def outcome(group, case):
    """What a case of the group expects, among the outcomes its group can
    have; None for a group whose cases all expect the same."""
    if group.kind in ("DECAPS", "SEED_DECAPS"):
        if group.kind == "DECAPS":
            z = bytes.fromhex(case.fields["sk"])[-32:]
        else:
            z = bytes.fromhex(case.fields["seed"])[32:]
        ct = bytes.fromhex(case.fields["ct"])
        rejection = hashlib.shake_256(z + ct).digest(32)
        if rejection == bytes.fromhex(case.fields["ss"]):
            return "ciphertext rejected: the shared secret is J(z || c)"
        return "ciphertext accepted"
    if group.kind in ("CHECK_PK", "CHECK_SK"):
        return "valid key" if case.valid else "invalid key"
    return None


# Outcomes each kind of group must have in the pinned revision, and so in
# the subset.
OUTCOMES = {"KEYGEN": 1, "ENCAPS": 1, "SEED_DECAPS": 2, "DECAPS": 2,
            "CHECK_PK": 2, "CHECK_SK": 2}


def subset(groups):
    """Keep, in every group, the first case of each outcome."""
    for group in groups:
        group.total = len(group.cases)
        if group.kind == "UNSUPPORTED":
            continue  # listed whole: its cases have no data
        kept, seen = [], set()
        for case in group.cases:
            what = outcome(group, case)
            if what not in seen:
                seen.add(what)
                case.note = what
                kept.append(case)
        if len(kept) != OUTCOMES[group.kind]:
            raise fmt.FormatError(
                f"{group.file}, {group.name}: {len(kept)} outcomes among its "
                f"cases, expected {OUTCOMES[group.kind]}")
        group.cases = kept


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path, required=True, help="header to write")
    parser.add_argument("--check", action="store_true",
                        help="do not write: fail if --out is out of date")
    parser.add_argument("--subset", action="store_true",
                        help="from every group, the first case of each outcome")
    parser.add_argument("--dir", type=Path, help="cache directory of pinned.py")
    parser.add_argument("--offline", action="store_true", default=None,
                        help="do not download; a missing file is an error")
    args = parser.parse_args()

    source = pinned.SOURCES["acvp"]
    try:
        base = pinned.fetch("acvp", args.dir, args.offline)
        groups, versions = read(base)
        total = sum(len(group.cases) for group in groups)
        if total != EXPECTED_CASES:
            raise fmt.FormatError(f"{total} cases, expected {EXPECTED_CASES}")
        if args.subset:
            subset(groups)
    except (pinned.PinnedError, fmt.FormatError, KeyError, ValueError) as error:
        print(f"FAILED: {type(error).__name__}: {error}", file=sys.stderr)
        return 1

    title = f"NIST ACVP-Server, ML-KEM (FIPS 203), commit {source['revision']}"
    lines = ["Source:    https://github.com/usnistgov/ACVP-Server (gen-val/json-files)",
             f"           commit {source['revision']}",
             f"           {', '.join(versions)}",
             "",
             "A seed is d || z, in that order."]
    generator = Path(__file__).name
    print(f"{title}: {total} cases read in {len(groups)} groups")
    if args.subset:
        kept = sum(len(group.cases) for group in groups)
        title += f", {kept} of its {total} cases"
        generator += " --subset"
        lines += ["",
                  f"A subset: {kept} of the {total} cases. From every group, the first case",
                  "of each outcome: for a decapsulation, a ciphertext that is accepted and",
                  "one that is rejected; for a key check, a valid key and an invalid one.",
                  "The host tests of the repository run all the cases."]
        print(f"subset: {kept} cases")
    text = fmt.render("acvp", title, generator, lines, groups)
    fmt.summary(groups)
    return fmt.write(args.out, text, args.check)


if __name__ == "__main__":
    sys.exit(main())
