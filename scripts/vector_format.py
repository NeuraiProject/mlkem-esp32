# SPDX-License-Identifier: Apache-2.0
"""
The C header that gen_acvp_vectors.py and gen_wycheproof_vectors.py write.

Both sources end up in the same two tables, so that one program can run
either: a table of groups and a table of cases, each case pointing at its
group. Byte strings are hex string literals copied verbatim from the JSON
files, so that a case can be looked up there by file, group and tcId. A
field the source does not give is NULL; one it gives empty is "".

What a case asks for is its kind:

  KEYGEN       seed -> pk, sk
  SEED_DECAPS  seed, ct -> ss      the key pair is generated from the seed;
                                   pk, when given, is the expected public key
  ENCAPS       pk, m -> ct, ss     m is the randomness of the encapsulation
  DECAPS       sk, ct -> ss        pk, when given, is the public key inside sk
  CHECK_PK     pk -> valid
  CHECK_SK     sk -> valid
  UNSUPPORTED  a group the generator does not know. Its cases are listed
               with no data: whoever runs the table must count them as
               omitted, with the reason the group gives.

`valid` is what the source expects: for a check, the verdict; for the other
kinds, whether the operation must succeed. Expected outputs of a case that
must fail mean nothing.

A header may carry a part of the cases of its source. Each group still says
how many cases it has in the source, so that whoever runs the table can tell
how much of the source it ran.
"""

import sys
from pathlib import Path

KINDS = ("KEYGEN", "SEED_DECAPS", "ENCAPS", "DECAPS", "CHECK_PK", "CHECK_SK",
         "UNSUPPORTED")
FIELDS = ("seed", "pk", "sk", "ct", "m", "ss")
PARAMETER_SETS = {"ML-KEM-512": 512, "ML-KEM-768": 768, "ML-KEM-1024": 1024}

TYPES = """\
#ifndef MLKEM_VECTOR_TYPES_H
#define MLKEM_VECTOR_TYPES_H

typedef enum {
  VECTOR_KEYGEN,      /* seed -> pk, sk */
  VECTOR_SEED_DECAPS, /* seed, ct -> ss; pk, if given, is the expected one */
  VECTOR_ENCAPS,      /* pk, m -> ct, ss */
  VECTOR_DECAPS,      /* sk, ct -> ss; pk, if given, is the one inside sk */
  VECTOR_CHECK_PK,    /* pk -> valid */
  VECTOR_CHECK_SK,    /* sk -> valid */
  VECTOR_UNSUPPORTED  /* not understood by the generator: see reason */
} vector_kind_t;

typedef struct {
  const char *file;   /* file of the source this group was read from */
  const char *name;   /* the group in that file */
  int level;          /* 512, 768 or 1024; 0 if not understood */
  vector_kind_t kind;
  unsigned cases;     /* cases this group has in the file of the source */
  const char *reason; /* VECTOR_UNSUPPORTED: why; otherwise NULL */
} vector_group_t;

typedef struct {
  unsigned group; /* index in the table of groups */
  unsigned id;    /* tcId in the file */
  int valid;      /* what the source expects: 1 valid, 0 invalid */
  /* Hex. NULL: the source does not give it. */
  const char *seed, *pk, *sk, *ct, *m, *ss;
} vector_case_t;

#endif /* MLKEM_VECTOR_TYPES_H */
"""


class FormatError(Exception):
    """The source has something the generator does not know how to read."""


class Case:
    def __init__(self, tc_id, valid=True, **fields):
        unknown = set(fields) - set(FIELDS)
        if unknown:
            raise FormatError(f"unknown fields {sorted(unknown)}")
        self.id = tc_id
        self.valid = valid
        self.fields = fields
        self.note = None  # a comment for the header, next to the case


class Group:
    def __init__(self, file, name, level, kind, reason=None):
        assert kind in KINDS
        self.file = file
        self.name = name
        self.level = level
        self.kind = kind
        self.reason = reason
        self.cases = []
        self.total = None  # cases in the source, when not all are in `cases`

    def source_cases(self):
        return len(self.cases) if self.total is None else self.total


def hex_field(value, where):
    """A byte string of the source: an even number of hex digits."""
    if not isinstance(value, str):
        raise FormatError(f"{where}: not a string")
    if len(value) % 2 != 0 or any(c not in "0123456789abcdefABCDEF"
                                  for c in value):
        raise FormatError(f"{where}: not a hex string")
    return value


def take(test, expected_keys, optional_keys, where):
    """Check that a test case has the fields the generator expects and no
    others, so that nothing in the source is ignored without notice."""
    keys = set(test)
    missing = set(expected_keys) - keys
    extra = keys - set(expected_keys) - set(optional_keys)
    if missing or extra:
        raise FormatError(f"{where}: missing fields {sorted(missing)}, "
                          f"unexpected fields {sorted(extra)}")


def literal(text):
    if text is None:
        return "NULL"
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def render(prefix, title, generator, source_lines, groups):
    """The text of the header. `prefix` names the tables (<prefix>_groups,
    <prefix>_cases) and the macros (<PREFIX>_GROUPS, <PREFIX>_CASES)."""
    upper = prefix.upper()
    total = sum(len(group.cases) for group in groups)
    out = ["/*",
           f" * {title} -- GENERATED, do not edit.",
           " *",
           f" * Generator: scripts/{generator}",
           *(f" * {line}".rstrip() for line in source_lines),
           " *",
           " * Hex strings are copied verbatim from the JSON files. The format is",
           " * described in scripts/vector_format.py.",
           " */",
           "",
           f"#ifndef {upper}_VECTORS_H",
           f"#define {upper}_VECTORS_H",
           "",
           "#include <stddef.h>",
           "",
           TYPES,
           f"#define {upper}_TITLE {literal(title)}",
           f"#define {upper}_GROUPS {len(groups)}",
           f"#define {upper}_CASES {total}",
           "",
           f"static const vector_group_t {prefix}_groups[{upper}_GROUPS] = {{"]
    for group in groups:
        out.append(f"  {{{literal(group.file)}, {literal(group.name)}, "
                   f"{group.level}, VECTOR_{group.kind}, {group.source_cases()}, "
                   f"{literal(group.reason)}}},")
    out += ["};", "",
            f"static const vector_case_t {prefix}_cases[{upper}_CASES] = {{"]
    for index, group in enumerate(groups):
        out.append(f"  /* {group.file}, {group.name} */")
        for case in group.cases:
            values = ", ".join(literal(case.fields.get(field))
                               for field in FIELDS)
            if case.note:
                out.append(f"  /* tcId {case.id}: {case.note} */")
            out.append(f"  {{{index}, {case.id}, {1 if case.valid else 0}, "
                       f"{values}}},")
    out += ["};", "", f"#endif /* {upper}_VECTORS_H */", ""]
    return "\n".join(out)


def summary(groups, stream=sys.stdout):
    """What was read, by file. The groups are in the header."""
    by_file = {}
    for group in groups:
        by_file.setdefault(group.file, []).append(group)
    for file, file_groups in by_file.items():
        print(f"  {file}: {sum(len(g.cases) for g in file_groups)} cases "
              f"in {len(file_groups)} groups", file=stream)


def write(path: Path, text: str, check: bool) -> int:
    """Write the header, or with `check` compare it with the one there."""
    if check:
        if not path.exists() or path.read_text() != text:
            print(f"FAILED: {path} is not what the generator writes now",
                  file=sys.stderr)
            return 1
        print(f"{path} is up to date")
        return 0
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)
    print(f"wrote {path}")
    return 0
