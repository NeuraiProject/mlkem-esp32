#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""
Generate a C header with the Wycheproof test vectors of ML-KEM.

The vectors are the ones of the C2SP Wycheproof repository, at the commit
pinned in scripts/pinned.py and with the hashes of scripts/pinned.sha256:
  https://github.com/C2SP/wycheproof  testvectors_v1
    mlkem_{512,768,1024}_keygen_seed_test.json
    mlkem_{512,768,1024}_test.json
    mlkem_{512,768,1024}_encaps_test.json
    mlkem_{512,768,1024}_semi_expanded_decaps_test.json

How each case is read follows mlkem-native's own Wycheproof client and
program (test/wycheproof/wycheproof_client.py,
test/wycheproof/wycheproof_mlkem.c):

  MLKEMKeyGen                 seed -> ek, dk; every case is valid
  MLKEMTest                   seed, c -> K: the key pair is generated from
                              the seed, ek is the expected public key
  MLKEMEncapsTest             ek, m -> c, K
  MLKEMDecapsValidationTest   dk, c -> K

Many of these cases carry an input of the wrong length, and say so only in
their flags and comments. Nothing is filtered here: every case is emitted as
it is, and the test that runs the header passes each input with its own
length.

Every case of the files is emitted and the total must be EXPECTED_CASES. A
group this script does not know is emitted as unsupported, with the reason,
so that the test that runs the header reports its cases as omitted instead
of never seeing them.

Usage:
  scripts/gen_wycheproof_vectors.py --out build/wycheproof_vectors.h
  scripts/gen_wycheproof_vectors.py --offline --out build/wycheproof_vectors.h
  scripts/gen_wycheproof_vectors.py --check --out build/wycheproof_vectors.h

The JSON files are downloaded once and checked on every run: see
scripts/pinned.py, which also explains --dir and --offline.
"""

import argparse
import json
import sys
from pathlib import Path

import pinned
import vector_format as fmt

# Cases in the pinned revision. A change of revision that changes this must
# be reviewed, here and in the tables of test/host/vectors.cpp.
EXPECTED_CASES = 1725

KIND_OF_TYPE = {
    "MLKEMKeyGen": "KEYGEN",
    "MLKEMTest": "SEED_DECAPS",
    "MLKEMEncapsTest": "ENCAPS",
    "MLKEMDecapsValidationTest": "DECAPS",
}
# Fields a case may have besides the ones each kind requires.
COMMON = ("comment", "flags")


def read_group(file, position, group):
    source = group.get("source", {})
    described = (f"group {position}, {group.get('parameterSet')}, "
                 f"{group.get('type')}, {source.get('name')} "
                 f"{source.get('version')}")
    where = f"{file}, {described}"
    known = {"type", "source", "parameterSet", "tests"}
    if set(group) - known:
        raise fmt.FormatError(f"{where}: unexpected group fields "
                              f"{sorted(set(group) - known)}")

    level = fmt.PARAMETER_SETS.get(group.get("parameterSet"), 0)
    kind = KIND_OF_TYPE.get(group.get("type"), "UNSUPPORTED")
    reason = None
    if level == 0:
        kind = "UNSUPPORTED"
        reason = f"unknown parameter set {group.get('parameterSet')}"
    elif kind == "UNSUPPORTED":
        reason = f"unknown group type {group.get('type')}"
    out = fmt.Group(file, described, level, kind, reason)

    for test in group["tests"]:
        tc_id = test["tcId"]
        at = f"{where}, tcId {tc_id}"

        def h(key):
            return fmt.hex_field(test[key], f"{at}, {key}")

        if kind == "UNSUPPORTED":
            out.cases.append(fmt.Case(tc_id))
            continue
        if test.get("result") not in ("valid", "invalid"):
            raise fmt.FormatError(f"{at}: result {test.get('result')!r}")
        valid = test["result"] == "valid"

        if kind == "KEYGEN":
            fmt.take(test, {"tcId", "result", "seed", "ek", "dk"}, COMMON, at)
            if not valid:
                raise fmt.FormatError(f"{at}: a key generation case that is "
                                      "not valid")
            case = fmt.Case(tc_id, seed=h("seed"), pk=h("ek"), sk=h("dk"))
        elif kind == "SEED_DECAPS":
            # ek is missing where the seed has a wrong length.
            fmt.take(test, {"tcId", "result", "seed", "c", "K"},
                     COMMON + ("ek",), at)
            fields = {"seed": h("seed"), "ct": h("c"), "ss": h("K")}
            if "ek" in test:
                fields["pk"] = h("ek")
            case = fmt.Case(tc_id, valid, **fields)
        elif kind == "ENCAPS":
            fmt.take(test, {"tcId", "result", "ek", "m", "c", "K"}, COMMON, at)
            case = fmt.Case(tc_id, valid, pk=h("ek"), m=h("m"), ct=h("c"),
                            ss=h("K"))
        else:  # DECAPS
            # K is missing where decapsulation must fail.
            fmt.take(test, {"tcId", "result", "dk", "c", "ek"},
                     COMMON + ("K",), at)
            fields = {"sk": h("dk"), "ct": h("c"), "pk": h("ek")}
            if "K" in test:
                fields["ss"] = h("K")
            elif valid:
                raise fmt.FormatError(f"{at}: valid, and no shared secret")
            case = fmt.Case(tc_id, valid, **fields)
        out.cases.append(case)
    return out


def read(base: Path):
    groups = []
    for file in pinned.SOURCES["wycheproof"]["files"]:
        data = json.loads((base / file).read_text())
        if data.get("algorithm") != "ML-KEM":
            raise fmt.FormatError(f"{file}: algorithm {data.get('algorithm')}")
        file_groups = [read_group(file, position, group)
                       for position, group in enumerate(data["testGroups"])]
        cases = sum(len(group.cases) for group in file_groups)
        if cases != data.get("numberOfTests"):
            raise fmt.FormatError(f"{file}: {cases} cases, the file says "
                                  f"{data.get('numberOfTests')}")
        groups += file_groups
    return groups


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path, required=True, help="header to write")
    parser.add_argument("--check", action="store_true",
                        help="do not write: fail if --out is out of date")
    parser.add_argument("--dir", type=Path, help="cache directory of pinned.py")
    parser.add_argument("--offline", action="store_true", default=None,
                        help="do not download; a missing file is an error")
    args = parser.parse_args()

    source = pinned.SOURCES["wycheproof"]
    try:
        base = pinned.fetch("wycheproof", args.dir, args.offline)
        groups = read(base)
        total = sum(len(group.cases) for group in groups)
        if total != EXPECTED_CASES:
            raise fmt.FormatError(f"{total} cases, expected {EXPECTED_CASES}")
    except (pinned.PinnedError, fmt.FormatError, KeyError, ValueError) as error:
        print(f"FAILED: {type(error).__name__}: {error}", file=sys.stderr)
        return 1

    title = f"C2SP Wycheproof, ML-KEM, commit {source['revision']}"
    text = fmt.render(
        "wycheproof", title, Path(__file__).name,
        ["Source:    https://github.com/C2SP/wycheproof (testvectors_v1)",
         f"           commit {source['revision']}",
         "",
         "The ids of the cases start again in each file."],
        groups)
    print(f"{title}: {total} cases read in {len(groups)} groups")
    fmt.summary(groups)
    return fmt.write(args.out, text, args.check)


if __name__ == "__main__":
    sys.exit(main())
