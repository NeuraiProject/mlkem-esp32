#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""
Drive the firmware of test/nvs_device on a board: the functional test of the
NVS classes, and resets in the middle of saves.

The firmware keeps two records of ML-KEM-1024, one stored as a seed and one
as a secret key, and knows two identities, A and B. At every start it says
what each record holds (EMPTY, A, B or INVALID), where A or B means that the
public key and the whole secret key loaded are those of that identity, and
it writes nothing until told to. See src/main.cpp.

This script resets the board through the reset line of its USB serial port
and follows these steps:

  functional  the firmware's own test of the NVS functions: every line must
              be a PASS.

  1. start    erase both records and reset: both must be EMPTY. Save A, wait
              for the confirmation, reset: both must be exactly A. This is
              the only moment an empty record is accepted.
  2. control  save B, wait for the confirmation, reset: both must be exactly
              B. Finding A is a failure, because the save was confirmed. A
              storage that never replaces what it holds does not get past
              this step.
  3. resets   tell the firmware to save A and B in turn without end, and
              reset it at a random moment; 100 times. After every reset each
              record must be A or B: either is right, because the reset can
              fall before or after the replacement takes effect. Both
              identities must show up in each record among the 100 starts;
              if not, the test proves nothing and must be repeated.
  4. final    save A, confirm, reset: exactly A. Then the same with B. The
              storage must still take saves after the hundred interruptions.

A record that is missing (after step 1), damaged or mixed at any start is a
failure.

This shows what resets do, not what power cuts do. A real power cut can
leave a flash page half written or half erased, and this script cannot
produce one. What a reset does to the flash depends on the board: on an
ESP32-P4 board it left the erase of a page unfinished, and a later save was
refused for that (docs/measurements.md).

Usage:
  reboots.py --port /dev/ttyUSB0                everything
  reboots.py --port /dev/ttyUSB0 --only resets  or: --only functional
  reboots.py --port ... --resets 100 --seed 1 --log nvs_device.log
  reboots.py --self-test                        check this script itself,
                                                against simulated boards that
                                                behave well and badly

Needs pyserial (pip install pyserial), except for --self-test.

Exit status: 0 passed, 1 failed, 2 not conclusive or not run.
"""

import argparse
import random
import sys
import time

RECORDS = ("seed", "key")
START_TIMEOUT = 20.0      # seconds for the firmware to say READY after a reset
COMMAND_TIMEOUT = 60.0    # seconds for a save or an erase
FUNCTIONAL_TIMEOUT = 300.0


class Failure(Exception):
    """The board did something the test does not accept."""


class Inconclusive(Exception):
    """The test ran, but what it saw proves nothing."""


################################ Boards #####################################

class SerialBoard:
    """A real board on a serial port."""

    def __init__(self, port, baud):
        import serial  # pyserial
        self.serial = serial.Serial()
        self.serial.port = port
        self.serial.baudrate = baud
        self.serial.timeout = 0.005
        # Set before opening, so that opening the port does not reset the
        # board or hold it in the bootloader.
        self.serial.dtr = False
        self.serial.rts = False
        self.serial.open()
        self.pending = b""

    def reset(self):
        """Pulse the reset line (EN), with the boot pin (IO0) released."""
        self.serial.dtr = False
        self.serial.rts = True
        time.sleep(0.1)
        self.serial.reset_input_buffer()
        self.pending = b""
        self.serial.rts = False

    def send(self, command):
        self.serial.write(command.encode() + b"\n")
        self.serial.flush()

    def lines_for(self, seconds):
        """The complete lines received during `seconds`."""
        lines = []
        deadline = time.monotonic() + seconds
        while True:
            self.pending += self.serial.read(4096)
            while b"\n" in self.pending:
                line, self.pending = self.pending.split(b"\n", 1)
                lines.append(line.decode("utf-8", "replace").strip())
            if time.monotonic() >= deadline:
                return lines


class SimulatedBoard:
    """A stand-in for the board and its firmware, for --self-test. Time is
    simulated: nothing here sleeps.

    behaviour:
      good         what the firmware and NVS are meant to do
      keeps-first  a save is confirmed but does not replace what is stored
      torn         a reset in the middle of a write leaves the record damaged
      loses        a reset in the middle of a write leaves the record empty
      slow         a save takes longer than any wait before a reset
      refuses      the third save of an alternation is refused
      dead         does not start again after the fifth reset
      bad-function the functional test has a line that fails
    """

    SEED_WRITE = 0.03  # seconds, simulated
    KEY_WRITE = 0.12

    def __init__(self, behaviour, rng):
        self.behaviour = behaviour
        self.rng = rng
        self.records = {"seed": "EMPTY", "key": "EMPTY"}
        self.output = []
        self.alternating = False
        self.elapsed = 0.0   # time since the alternation started
        self.progress = 0.0  # time its finished writes took
        self.writes = 0      # writes finished: two per save, seed then key
        self.resets = 0
        self.dead = False

    def write_time(self, record):
        if self.behaviour == "slow":
            return 1000.0
        return self.SEED_WRITE if record == "seed" else self.KEY_WRITE

    def store(self, record, identity):
        if self.behaviour == "keeps-first" and self.records[record] != "EMPTY":
            return
        self.records[record] = identity

    def advance(self, seconds):
        """Let an alternation run for `seconds`. Returns the record being
        written when the time is up, or None."""
        if not self.alternating:
            return None
        self.elapsed += seconds
        while True:
            save = self.writes // 2 + 1
            record = RECORDS[self.writes % 2]
            identity = "A" if save % 2 == 1 else "B"
            if self.behaviour == "refuses" and save == 3:
                self.output.append("ERROR alternate: save 3, A, seed record: "
                                   "NVS write failed")
                self.output.append("READY")
                self.alternating = False
                return None
            needed = self.write_time(record)
            if self.progress + needed > self.elapsed:
                return record
            self.progress += needed
            self.store(record, identity)
            self.writes += 1
            if self.writes % 2 == 0:
                self.output.append(f"SAVED {identity} {save}")

    def reset(self):
        writing = self.advance(0.0)
        if writing is not None and self.progress < self.elapsed:
            # The reset fell in the middle of a write.
            if self.behaviour == "torn":
                self.records[writing] = "INVALID: does not load: stored " \
                                        "record is damaged or unknown"
            elif self.behaviour == "loses":
                self.records[writing] = "EMPTY"
        self.alternating = False
        self.resets += 1
        self.output = []
        if self.behaviour == "dead" and self.resets > 5:
            self.dead = True
            return
        self.output += ["ets Jul 29 2019 12:21:46", "", "NVS-DEVICE START"]
        self.output += [f"RECORD {r}: {self.records[r]}" for r in RECORDS]
        self.output.append("READY")

    def send(self, command):
        if self.dead:
            return
        if command == "erase":
            self.records = {"seed": "EMPTY", "key": "EMPTY"}
            self.output += ["DONE erase", "READY"]
        elif command in ("save A", "save B"):
            if self.behaviour == "slow":
                return  # never answers in time
            for record in RECORDS:
                self.store(record, command[-1])
            self.output += [f"DONE {command}", "READY"]
        elif command == "alternate":
            self.alternating = True
            self.elapsed = 0.0
            self.progress = 0.0
            self.writes = 0
            self.output.append("ALTERNATING")
        elif command == "functional":
            bad = self.behaviour == "bad-function"
            self.output += ["[PASS] erase: succeeds, whether there was a key or not",
                            f"[{'FAIL' if bad else 'PASS'}] full: saveKeypair() "
                            "is refused with NO_SPACE",
                            "Results: " + ("SOME TESTS FAILED" if bad
                                           else "ALL TESTS PASSED"),
                            "DONE functional", "READY"]
        else:
            self.output += [f"ERROR {command}: unknown command", "READY"]

    def lines_for(self, seconds):
        self.advance(seconds)
        lines, self.output = self.output, []
        return lines


################################# The test ##################################

class Test:
    def __init__(self, board, log, rng, max_delay):
        self.board = board
        self.log = log
        self.rng = rng
        self.max_delay = max_delay
        self.unread = []  # lines received after the one a wait ended on

    def note(self, text):
        print(text)
        if self.log is not None:
            self.log.write(f"# {text}\n")
            self.log.flush()

    def read(self, seconds):
        lines = self.board.lines_for(seconds)
        if self.log is not None:
            for line in lines:
                self.log.write(f"{line}\n")
        lines, self.unread = self.unread + lines, []
        return lines

    def wait_for(self, final, timeout, what):
        """Read until a line for which final(line) is true. Returns all the
        lines read, that one included."""
        lines = []
        waited = 0.0
        while waited < timeout:
            new = self.read(0.01)
            waited += 0.01
            for index, line in enumerate(new):
                if final(line):
                    self.unread = new[index + 1:]
                    return lines + new[:index + 1]
            lines += new
        raise Failure(f"{what}: no answer in {timeout:.0f} seconds")

    def start(self):
        """Reset the board; return what it says its records hold."""
        self.board.reset()
        self.unread = []
        lines = self.wait_for(lambda line: line == "READY", START_TIMEOUT,
                              "the firmware did not start after a reset")
        if "NVS-DEVICE START" not in lines:
            raise Failure("READY without the start of the firmware before it")
        lines = lines[len(lines) - lines[::-1].index("NVS-DEVICE START"):]
        errors = [line for line in lines if line.startswith("ERROR")]
        if errors:
            raise Failure(f"at start: {errors[0]}")
        report = {}
        for line in lines:
            if line.startswith("RECORD "):
                record, _, value = line[len("RECORD "):].partition(": ")
                report[record] = value
        if set(report) != set(RECORDS):
            raise Failure(f"the start did not report both records: {report}")
        return report

    def command(self, command, timeout=COMMAND_TIMEOUT):
        """Send a command and wait for its confirmation."""
        self.board.send(command)
        lines = self.wait_for(
            lambda line: line == f"DONE {command}" or line.startswith("ERROR"),
            timeout, f"'{command}'")
        if lines[-1] != f"DONE {command}":
            raise Failure(f"'{command}' was not confirmed: {lines[-1]}")
        return lines

    def expect(self, report, wanted, when):
        for record in RECORDS:
            if report[record] != wanted:
                raise Failure(f"{when}: the {record} record must be {wanted} "
                              f"and is {report[record]}")
        self.note(f"  {when}: both records are {wanted}")

    def functional(self):
        self.note("functional: the firmware's test of the NVS functions")
        self.start()
        lines = self.command("functional", FUNCTIONAL_TIMEOUT)
        passed = [line for line in lines if line.startswith("[PASS]")]
        failed = [line for line in lines if line.startswith("[FAIL]")]
        for line in failed:
            self.note(f"  {line}")
        if failed or "Results: ALL TESTS PASSED" not in lines or not passed:
            raise Failure(f"functional test: {len(failed)} checks failed, "
                          f"{len(passed)} passed")
        self.note(f"  {len(passed)} checks, all passed")

    def resets(self, count):
        self.note("1. start: erase, then save A")
        self.start()
        self.command("erase")
        self.expect(self.start(), "EMPTY", "after the erase and a reset")
        self.command("save A")
        self.expect(self.start(), "A", "after saving A and a reset")

        self.note("2. control: save B")
        self.command("save B")
        self.expect(self.start(), "B", "after saving B and a reset")

        self.note(f"3. resets: {count} resets at random moments while A and "
                  "B are saved in turn")
        seen = {record: {"A": 0, "B": 0} for record in RECORDS}
        for number in range(1, count + 1):
            self.board.send("alternate")
            self.wait_for(lambda line: line == "ALTERNATING", COMMAND_TIMEOUT,
                          "'alternate'")
            delay = self.rng.uniform(0.0, self.max_delay)
            lines = self.read(delay)
            errors = [line for line in lines if line.startswith("ERROR")]
            if errors:
                raise Failure(f"reset {number}: a save was refused while "
                              f"alternating: {errors[0]}")
            saves = sum(1 for line in lines if line.startswith("SAVED "))
            report = self.start()
            for record in RECORDS:
                if report[record] not in ("A", "B"):
                    raise Failure(
                        f"reset {number}, {delay:.3f} s and {saves} saves "
                        f"into the alternation: the {record} record is "
                        f"{report[record]}")
                seen[record][report[record]] += 1
            self.note(f"  reset {number:3d} after {delay:.3f} s, {saves:2d} "
                      f"saves: seed {report['seed']}, key {report['key']}")
        for record in RECORDS:
            self.note(f"  {record} record: A in {seen[record]['A']} starts, "
                      f"B in {seen[record]['B']}")
        missing = [record for record in RECORDS if 0 in seen[record].values()]
        if missing:
            raise Inconclusive(
                f"the {' and the '.join(missing)} record held the same "
                f"identity after all {count} resets: nothing shows that the "
                "resets fell while it was being replaced. Repeat, with "
                "another --max-delay if the saves are slower or faster "
                "than it assumes")

        self.note("4. final: the storage still takes saves")
        self.command("save A")
        self.expect(self.start(), "A", "after saving A and a reset")
        self.command("save B")
        self.expect(self.start(), "B", "after saving B and a reset")


def run(board, only, count, rng, max_delay, log):
    """Returns the exit status."""
    test = Test(board, log, rng, max_delay)
    try:
        if only in (None, "functional"):
            test.functional()
        if only in (None, "resets"):
            test.resets(count)
    except Failure as failure:
        test.note(f"FAILED: {failure}")
        return 1
    except Inconclusive as inconclusive:
        test.note(f"NOT CONCLUSIVE: {inconclusive}")
        return 2
    if only == "functional":
        test.note("PASSED.")
    else:
        test.note("PASSED. This shows what resets do, not what power cuts do.")
    return 0


def self_test():
    """Every simulated board must get the verdict its behaviour deserves."""
    expected = {"good": 0, "keeps-first": 1, "torn": 1, "loses": 1, "slow": 1,
                "refuses": 1, "dead": 1, "bad-function": 1}
    wrong = 0
    for behaviour, status in expected.items():
        print(f"--- simulated board: {behaviour}")
        rng = random.Random(1)
        got = run(SimulatedBoard(behaviour, rng), None, 100, rng, 1.0, None)
        if got != status:
            print(f"SELF-TEST FAILED: status {got}, expected {status}")
            wrong += 1
    # Resets that all fall before the first save is over: the same identity
    # every time, which must not count as a pass.
    print("--- simulated board: good, with resets that come too early")
    rng = random.Random(1)
    got = run(SimulatedBoard("good", rng), "resets", 100, rng, 0.01, None)
    if got != 2:
        print(f"SELF-TEST FAILED: status {got}, expected 2")
        wrong += 1
    print("SELF-TEST FAILED" if wrong else "SELF-TEST PASSED")
    return 1 if wrong else 0


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", help="serial port of the board")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--only", choices=("functional", "resets"),
                        help="run one part only")
    parser.add_argument("--resets", type=int, default=100,
                        help="resets of step 3 (default: 100)")
    parser.add_argument("--max-delay", type=float, default=1.0,
                        help="longest wait before a reset of step 3, in "
                             "seconds (default: 1.0)")
    parser.add_argument("--seed", type=int,
                        help="seed of the random waits, to repeat a run")
    parser.add_argument("--log", help="file for everything the board says")
    parser.add_argument("--self-test", action="store_true",
                        help="check this script against simulated boards")
    args = parser.parse_args()

    if args.self_test:
        return self_test()
    if not args.port:
        parser.error("--port is needed (or --self-test)")
    seed = args.seed if args.seed is not None else random.SystemRandom().randrange(2 ** 32)
    print(f"seed of the random waits: {seed}")
    try:
        board = SerialBoard(args.port, args.baud)
    except ImportError:
        print("pyserial is needed: pip install pyserial", file=sys.stderr)
        return 2
    except OSError as error:
        print(f"cannot open {args.port}: {error}", file=sys.stderr)
        return 2
    log = open(args.log, "w", encoding="utf-8") if args.log else None
    try:
        if log is not None:
            log.write(f"# seed of the random waits: {seed}\n")
        return run(board, args.only, args.resets, random.Random(seed),
                   args.max_delay, log)
    finally:
        if log is not None:
            log.close()


if __name__ == "__main__":
    sys.exit(main())
