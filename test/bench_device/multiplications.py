#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""
What the multiplications measured by test/bench_device are made of, and
whether they are the ones the library uses.

mlkem-native's defence against timing attacks assumes that a multiplication
takes the same time whatever its operands. test/bench_device measures that on
the board, for the functions named bench_* in its src/main.cpp. Which
instructions those functions are, and which ones the library is made of, is
decided by the compiler: this script reads both from the disassembly of a
build, and checks that

  - every multiplication instruction in the code of the library is also in a
    measured function;
  - the library has no division instruction, except in the functions listed
    in KNOWN_DIVISIONS, whose operands are public;
  - the library calls no arithmetic routine of the compiler's runtime
    (__mulsi3, __udivsi3...), which would be code nobody has measured.

Usage:
  multiplications.py --objdump <objdump> --firmware <firmware.elf> \\
                     --library <libmlkem-esp32.a>
  multiplications.py --self-test

<objdump> is the one of the toolchain that built the firmware, for example
~/.platformio/packages/toolchain-xtensa-esp-elf/bin/xtensa-esp32s3-elf-objdump.
PlatformIO leaves the other two files in the build directory of the
environment: .pio/build/<environment>/firmware.elf and, under a directory
named lib<number>, libmlkem-esp32.a.

Exit status: 0 the measurement covers the library, 1 it does not, 2 the
files could not be read.
"""

import argparse
import re
import subprocess
import sys

# Functions of the library where a division is expected, and why its
# operands are not secret. A division anywhere else is reported: somebody
# has to look at it before it goes on this list.
KNOWN_DIVISIONS = {
    "shake256x4": "the length of the output over the rate of SHAKE-256, "
                  "both public",
    "gen_matrix": "the index of an entry of the public matrix over its "
                  "rank, 2, 3 or 4",
}

MULTIPLICATION = re.compile(r"^u?mul")          # Xtensa and RISC-V
DIVISION = re.compile(r"^(quo|rem|div)")
HELPER = re.compile(r"\b__(?:mul|u?div|u?mod|u?divmod)[sdt]i[0-9]\b")

SECTION = re.compile(r"^Disassembly of section (\S+):")
SYMBOL = re.compile(r"^[0-9a-f]+ <([^>]+)>:$")
INSTRUCTION = re.compile(r"^\s*[0-9a-f]+:\s+(\S+)")


def measured_functions(disassembly):
    """{function: [mnemonic of every instruction]} for the bench_*
    functions of a disassembled firmware, and their text."""
    functions = {}
    text = {}
    current = None
    for line in disassembly.splitlines():
        symbol = SYMBOL.match(line)
        if symbol:
            name = symbol.group(1)
            if name.startswith(".L") or name.startswith(f"{current}+0x"):
                continue  # a label, or a place, inside the function
            # "name-0x10" and "name+0x10" are not symbols: objdump names so
            # what lies before or after one, such as a pool of constants.
            current = name if re.match(r"^bench_\w+$", name) else None
            if current:
                functions[current] = []
                text[current] = []
            continue
        if current is None:
            continue
        instruction = INSTRUCTION.match(line)
        if instruction:
            functions[current].append(instruction.group(1))
            text[current].append(line.strip())
        elif not line.strip():
            current = None
    return functions, text


def library_arithmetic(disassembly):
    """{mnemonic: {function: count}} for the multiplications and for the
    divisions of a disassembled library. A function is the section it was
    compiled into (.text.<function>)."""
    multiplications, divisions = {}, {}
    function = "?"
    for line in disassembly.splitlines():
        section = SECTION.match(line)
        if section:
            function = section.group(1)
            for prefix in (".text.", ".iram1.", ".literal."):
                if function.startswith(prefix):
                    function = function[len(prefix):]
            continue
        instruction = INSTRUCTION.match(line)
        if not instruction:
            continue
        mnemonic = instruction.group(1)
        if MULTIPLICATION.match(mnemonic):
            found = multiplications
        elif DIVISION.match(mnemonic):
            found = divisions
        else:
            continue
        uses = found.setdefault(mnemonic, {})
        uses[function] = uses.get(function, 0) + 1
    return multiplications, divisions


def known_division(function):
    for name, reason in KNOWN_DIVISIONS.items():
        if name in function:
            return reason
    return None


def short(function):
    return function.replace("PQCP_MLKEM_NATIVE_", "")


def report(firmware, library, symbols):
    """The lines of the report and the exit status, from the disassembly of
    the firmware, that of the library, and the symbol table of the
    library."""
    lines = []
    problems = []

    functions, text = measured_functions(firmware)
    measured = set()
    lines.append("Measured functions:")
    for name in sorted(functions):
        made_of = [m for m in functions[name]
                   if MULTIPLICATION.match(m) or DIVISION.match(m)]
        calls = [m for m in functions[name] if re.match(r"^(call|jal)", m)]
        lines.append(f"  {name:<14} {' '.join(made_of) or 'no multiplication'}"
                     + (f"   (and a call: {' '.join(calls)})" if calls else ""))
        measured.update(m for m in made_of if MULTIPLICATION.match(m))
        if not made_of:
            problems.append(f"{name} has no multiplication instruction: what "
                            "was measured is something else")
        if calls:
            problems.append(f"{name} calls another function: the "
                            "multiplication is not in it")
    if not functions:
        problems.append("the firmware has no function named bench_*")

    multiplications, divisions = library_arithmetic(library)
    lines.append("Multiplication instructions of the library:")
    for mnemonic in sorted(multiplications):
        uses = multiplications[mnemonic]
        where = ", ".join(sorted(short(f) for f in uses))
        state = "measured" if mnemonic in measured else "NOT MEASURED"
        lines.append(f"  {mnemonic:<14} {sum(uses.values()):3d}  {state}  "
                     f"in {where}")
        if mnemonic not in measured:
            problems.append(f"the library uses {mnemonic} (in {where}), "
                            "which is in no measured function")
    if not multiplications:
        problems.append("the library has no multiplication instruction: is "
                        "this the library?")

    lines.append("Division instructions of the library:")
    for mnemonic in sorted(divisions):
        for function in sorted(divisions[mnemonic]):
            reason = known_division(function)
            lines.append(f"  {mnemonic:<14} {divisions[mnemonic][function]:3d}"
                         f"  in {short(function)}: "
                         + (f"expected, {reason}" if reason else "NOT REVIEWED"))
            if not reason:
                problems.append(f"a division, {mnemonic}, in "
                                f"{short(function)}: nobody has looked at "
                                "whether its operands are secret")
    if not divisions:
        lines.append("  none")

    helpers = sorted(set(HELPER.findall(symbols)) | set(HELPER.findall(library)))
    lines.append("Arithmetic routines of the compiler's runtime that the "
                 "library calls:")
    lines.append("  " + (", ".join(helpers) or "none"))
    for helper in helpers:
        problems.append(f"the library calls {helper}, a routine that was not "
                        "measured")

    lines.append("Disassembly of the measured functions:")
    for name in sorted(text):
        lines.append(f"  {name}:")
        lines += [f"    {line}" for line in text[name]]

    if problems:
        lines += [f"NOT COVERED: {problem}" for problem in problems]
        return lines, 1
    lines.append(
        f"COVERED: the {len(multiplications)} multiplication instructions of "
        f"the library ({', '.join(sorted(multiplications))}) are all in "
        "measured functions; no division outside the expected ones; no "
        "routine of the compiler's runtime")
    return lines, 0


def objdump(tool, options, path):
    done = subprocess.run([tool] + options + [path], capture_output=True,
                          text=True, errors="replace")
    if done.returncode != 0:
        raise OSError(f"{tool} {' '.join(options)} {path}: "
                      f"{done.stderr.strip() or 'failed'}")
    return done.stdout


################################ Self-test ##################################

def firmware_text(functions):
    out = []
    address = 0x40370000
    for name, mnemonics in functions.items():
        # As older versions of objdump show the constants before a function.
        out.append(f"{address:08x} <{name}-0x8>:")
        out.append(f"{address:8x}:\t.byte\t0x00")
        out.append("")
        address += 8
        out.append(f"{address:08x} <{name}>:")
        for mnemonic in mnemonics:
            out.append(f"{address:8x}:\t{mnemonic}\ta2, a2, a3")
            address += 3
        out.append("")
    return "\n".join(out)


def library_text(functions):
    out = []
    for name, mnemonics in functions.items():
        out.append(f"Disassembly of section .text.{name}:")
        out.append("")
        out.append(f"00000000 <{name}>:")
        for offset, mnemonic in enumerate(mnemonics):
            out.append(f"{offset * 3:4x}:\t{mnemonic}\ta2, a2, a3")
            if offset == 0:
                out.append("00000003 <.L2>:")
        out.append("")
    return "\n".join(out)


def self_test():
    bench = {"bench_mul32": ["entry", "mull", "retw.n"],
             "bench_mul64": ["entry", "muluh", "mull", "xor", "retw.n"],
             "bench_fqmul": ["entry", "mul.aa.ll", "mul16u", "mula.aa.ll",
                             "retw.n"],
             "app_main": ["entry", "mulsh", "quou", "retw.n"]}
    good = {"PQCP_MLKEM_NATIVE_MLKEM_poly_ntt": ["mul.aa.ll", "mul16u",
                                                 "mula.aa.ll", "add"],
            "PQCP_MLKEM_NATIVE_MLKEM_poly_compress_d10": ["mull", "muluh"]}
    cases = [
        ("the library uses what was measured", bench, good, "", 0, "COVERED"),
        ("a division on public values, in a function on the list", bench,
         dict(good, PQCP_MLKEM_NATIVE_MLKEM_shake256x4=["mull", "quou", "remu"]),
         "", 0, "expected, the length"),
        ("a multiplication that is nowhere in the firmware's measured part",
         bench, dict(good, PQCP_MLKEM_NATIVE_MLKEM_poly_reduce=["mul16s"]),
         "", 1, "the library uses mul16s"),
        ("one that the firmware has, but not in a bench_* function", bench,
         dict(good, PQCP_MLKEM_NATIVE_MLKEM_poly_tomont=["mulsh"]), "", 1,
         "the library uses mulsh"),
        ("a division in another function", bench,
         dict(good, PQCP_MLKEM_NATIVE_MLKEM_poly_tomsg=["mull", "quou"]), "",
         1, "a division, quou, in MLKEM_poly_tomsg"),
        ("a routine of the compiler's runtime", bench, good,
         "00000000         *UND*\t00000000 __udivsi3\n", 1,
         "the library calls __udivsi3"),
        ("a firmware without measured functions",
         {"app_main": ["entry", "mull"]}, good, "", 1,
         "no function named bench_"),
        ("a measured function that calls a routine",
         dict(bench, bench_mul64=["entry", "call8", "retw.n"]), good, "", 1,
         "bench_mul64 has no multiplication instruction"),
        ("something that is not the library", bench,
         {"main": ["entry", "add", "retw.n"]}, "", 1,
         "the library has no multiplication instruction"),
        ("RISC-V mnemonics",
         {"bench_mul32": ["mul", "ret"], "bench_mul64": ["mul", "mulhu", "ret"]},
         {"PQCP_MLKEM_NATIVE_MLKEM_poly_ntt": ["mul", "mul", "srai"],
          "PQCP_MLKEM_NATIVE_MLKEM768_gen_matrix": ["divu", "remu"],
          "PQCP_MLKEM_NATIVE_MLKEM_poly_compress_d10": ["mul", "mulhu"]},
         "", 0, "COVERED"),
        ("RISC-V, a signed high multiplication that was not measured",
         {"bench_mul32": ["mul", "ret"], "bench_mul64": ["mul", "mulhu", "ret"]},
         {"PQCP_MLKEM_NATIVE_MLKEM_poly_ntt": ["mul", "mulh"]}, "", 1,
         "the library uses mulh "),
    ]
    wrong = 0
    for name, firmware, library, symbols, status, text in cases:
        lines, got = report(firmware_text(firmware), library_text(library),
                            symbols)
        ok = got == status and any(text in line for line in lines)
        print(f"[{'PASS' if ok else 'FAIL'}] {name}")
        if not ok:
            wrong += 1
            print(f"       status {got}, expected {status}, with: {text}")
            for line in lines:
                print(f"       {line}")
    print("SELF-TEST FAILED" if wrong else f"SELF-TEST PASSED: {len(cases)} cases")
    return 1 if wrong else 0


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--objdump", help="objdump of the toolchain")
    parser.add_argument("--firmware", help="firmware.elf of test/bench_device")
    parser.add_argument("--library", help="libmlkem-esp32.a of the same build")
    parser.add_argument("--self-test", action="store_true",
                        help="check this script against made-up disassemblies")
    args = parser.parse_args()

    if args.self_test:
        return self_test()
    if not (args.objdump and args.firmware and args.library):
        parser.error("--objdump, --firmware and --library are needed "
                     "(or --self-test)")
    try:
        version = subprocess.run([args.objdump, "--version"],
                                 capture_output=True, text=True)
        firmware = objdump(args.objdump, ["-d", "--no-show-raw-insn"],
                           args.firmware)
        library = objdump(args.objdump, ["-d", "-r", "--no-show-raw-insn"],
                          args.library)
        symbols = objdump(args.objdump, ["-t"], args.library)
    except OSError as error:
        print(error, file=sys.stderr)
        return 2
    print(f"objdump: {(version.stdout.splitlines() or ['?'])[0]}")
    lines, status = report(firmware, library, symbols)
    print("\n".join(lines))
    return status


if __name__ == "__main__":
    sys.exit(main())
