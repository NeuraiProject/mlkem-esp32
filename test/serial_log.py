#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""
Record what a board prints from its start until a given line.

Resets the board through the reset line of its USB serial port, prints every
line it sends and writes it to a file, each with the seconds since the
reset, and stops at the first line that matches --until, a regular
expression. The firmware of test/ and the examples end with a line that can
be named that way; docs/device-test.md gives the one of each.

This only records. It does not judge what the board says: the verdict is in
the text, and somebody has to read it.

Usage:
  serial_log.py --port /dev/ttyUSB0 --until '^Results:' --log bench.txt
  serial_log.py --port ... --until ... --log ... --timeout 600

Needs pyserial (pip install pyserial).

Exit status: 0 the line came, 1 it did not come in time, 2 the port could
not be opened.
"""

import argparse
import re
import sys
import time

OPEN_ATTEMPTS = 40        # the port of a board that has just been flashed
OPEN_INTERVAL = 0.25      # takes a moment to come back


def open_port(port, baud):
    """The port, open, with the reset and boot lines released; or None."""
    import serial  # pyserial
    connection = serial.Serial()
    connection.port = port
    connection.baudrate = baud
    connection.timeout = 0.05
    # Set before opening, so that opening the port does not reset the board
    # or hold it in the bootloader.
    connection.dtr = False
    connection.rts = False
    error = None
    for _ in range(OPEN_ATTEMPTS):
        try:
            connection.open()
            return connection, None
        except OSError as failure:
            error = failure
            time.sleep(OPEN_INTERVAL)
    return None, error


def main() -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", required=True, help="serial port of the board")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--until", required=True,
                        help="regular expression of the last line to record")
    parser.add_argument("--timeout", type=float, default=300.0,
                        help="seconds to wait for that line (default: 300)")
    parser.add_argument("--log", required=True, help="file for what the board says")
    args = parser.parse_args()
    try:
        last_line = re.compile(args.until)
    except re.error as error:
        parser.error(f"--until is not a regular expression: {error}")

    try:
        connection, error = open_port(args.port, args.baud)
    except ImportError:
        print("pyserial is needed: pip install pyserial", file=sys.stderr)
        return 2
    if connection is None:
        print(f"cannot open {args.port}: {error}", file=sys.stderr)
        return 2

    # Pulse the reset line (EN), with the boot pin (IO0) released.
    connection.dtr = False
    connection.rts = True
    time.sleep(0.1)
    connection.reset_input_buffer()
    connection.rts = False

    start = time.monotonic()
    pending = b""
    found = False
    with open(args.log, "w", encoding="utf-8") as log:
        while not found and time.monotonic() - start < args.timeout:
            try:
                pending += connection.read(4096)
            except OSError as failure:
                # The USB port of some boards goes away while the chip
                # resets. Say so in the log and open it again.
                log.write(f"# [{time.monotonic() - start:8.3f}] port lost: {failure}\n")
                try:
                    connection.close()
                except OSError:
                    pass
                connection, error = open_port(args.port, args.baud)
                if connection is None:
                    print(f"cannot open {args.port} again: {error}", file=sys.stderr)
                    return 2
                continue
            while b"\n" in pending and not found:
                raw, pending = pending.split(b"\n", 1)
                line = raw.decode("utf-8", "replace").rstrip("\r")
                log.write(f"[{time.monotonic() - start:8.3f}] {line}\n")
                log.flush()
                print(line, flush=True)
                found = last_line.search(line) is not None
        if not found:
            log.write(f"# [{time.monotonic() - start:8.3f}] no line matched "
                      f"{args.until!r} in {args.timeout:g} seconds\n")
    connection.close()
    if not found:
        print(f"no line matched {args.until!r} in {args.timeout:g} seconds",
              file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
