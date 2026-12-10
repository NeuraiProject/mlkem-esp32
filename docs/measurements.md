# Measurements

What the procedure of `docs/device-test.md` found on a real board: the time
and the memory of each operation, how long the multiplications take, and the
results of the tests that need a board. Every figure comes from what the
board printed during that run; those files are not kept in the repository.
Nothing is taken from the figures of another project.

## Setup

- Boards: three.

  | Chip | Revision | Processor | Flash | Measured on |
  | --- | --- | --- | --- | --- |
  | ESP32-S3 | v0.2 | Xtensa, two cores at 240 MHz | 16 MB | 9 December 2026 |
  | ESP32-C3 | v0.4 | RISC-V, one core at 160 MHz | 4 MB, inside the chip | 10 December 2026 |
  | ESP32-P4 | v3.2 | RISC-V, two cores at 400 MHz | 16 MB | 10 December 2026 |

  The ESP32-S3 and the ESP32-C3 were connected through the USB port of the
  chip, so their firmware was built with
  `-DARDUINO_USB_MODE=1 -DARDUINO_USB_CDC_ON_BOOT=1`. The ESP32-P4 was
  connected through the USB-UART bridge of its board. The board with the
  ESP32-S3 also has 8 MB of PSRAM, which these builds do not enable.
- Everything was run three times on the ESP32-S3 and on the ESP32-C3, once
  with each generation of the Arduino core for the ESP32:

  | Arduino core | ESP-IDF | Compiler | `espressif32` platform |
  | --- | --- | --- | --- |
  | 2.0.17 | v4.4.7 | GCC 8.4.0 | 6.13.0 |
  | 3.3.12 | v5.5.5 | GCC 14.2.0 | 8.0.0 |
  | 4.0.0 | v6.1.1 | GCC 15.2.0 | 9.0.0 |

  with the build options of PlatformIO and of arduino-cli as they come:
  optimized for size.
- The ESP32-P4 ran everything twice, with the cores 3.3.12 and 4.0.0: core
  2.0.17 does not support that chip. The `espressif32` platform has no
  board with an ESP32-P4, so the projects of `test/` were built with
  arduino-cli instead of PlatformIO, with the same options; "Reproducing",
  at the end, says how.
- Library: version 0.1.0 before its release, with mlkem-native v2.1.0. The
  library and the examples were the same on the three boards. So was the
  test firmware, except `test/nvs_device`, which was changed before it ran
  on the ESP32-P4 so that it ignores noise on its serial input.

**Only these three boards have been measured.** The library compiles for the
ESP32, and CI builds every firmware for it, but none of them has run on
that chip: nothing below says how long an operation takes there, how much
stack it uses, or how its processor multiplies.

## Time

`test/bench_device`, default build. Each operation runs 20 times, alone, in
a task of its own, with the radio off. The tables give the average; the
shortest run was never more than 1.3% below it.

ESP32-S3:

| Parameter set | Operation | Core 2.0.17 | Core 3.3.12 | Core 4.0.0 |
| --- | --- | --- | --- | --- |
| ML-KEM-512 | key generation | 3.45 ms | 3.21 ms | 3.54 ms |
| ML-KEM-512 | encapsulation | 3.98 ms | 3.77 ms | 4.15 ms |
| ML-KEM-512 | decapsulation | 4.84 ms | 4.53 ms | 4.93 ms |
| ML-KEM-768 | key generation | 5.50 ms | 5.09 ms | 5.60 ms |
| ML-KEM-768 | encapsulation | 6.11 ms | 5.76 ms | 6.29 ms |
| ML-KEM-768 | decapsulation | 7.34 ms | 6.84 ms | 7.46 ms |
| ML-KEM-1024 | key generation | 8.05 ms | 7.50 ms | 8.19 ms |
| ML-KEM-1024 | encapsulation | 8.93 ms | 8.44 ms | 9.11 ms |
| ML-KEM-1024 | decapsulation | 10.55 ms | 9.86 ms | 10.62 ms |

ESP32-C3:

| Parameter set | Operation | Core 2.0.17 | Core 3.3.12 | Core 4.0.0 |
| --- | --- | --- | --- | --- |
| ML-KEM-512 | key generation | 4.24 ms | 4.11 ms | 4.50 ms |
| ML-KEM-512 | encapsulation | 5.07 ms | 4.96 ms | 5.47 ms |
| ML-KEM-512 | decapsulation | 6.38 ms | 6.20 ms | 6.76 ms |
| ML-KEM-768 | key generation | 6.86 ms | 6.76 ms | 7.37 ms |
| ML-KEM-768 | encapsulation | 7.85 ms | 7.70 ms | 8.36 ms |
| ML-KEM-768 | decapsulation | 9.64 ms | 9.40 ms | 10.11 ms |
| ML-KEM-1024 | key generation | 10.32 ms | 10.15 ms | 10.97 ms |
| ML-KEM-1024 | encapsulation | 11.53 ms | 11.74 ms | 12.26 ms |
| ML-KEM-1024 | decapsulation | 13.81 ms | 13.94 ms | 14.55 ms |

ESP32-P4:

| Parameter set | Operation | Core 3.3.12 | Core 4.0.0 |
| --- | --- | --- | --- |
| ML-KEM-512 | key generation | 2.60 ms | 2.44 ms |
| ML-KEM-512 | encapsulation | 2.42 ms | 2.23 ms |
| ML-KEM-512 | decapsulation | 2.42 ms | 2.19 ms |
| ML-KEM-768 | key generation | 3.60 ms | 3.34 ms |
| ML-KEM-768 | encapsulation | 3.46 ms | 3.17 ms |
| ML-KEM-768 | decapsulation | 3.64 ms | 3.29 ms |
| ML-KEM-1024 | key generation | 4.90 ms | 4.48 ms |
| ML-KEM-1024 | encapsulation | 4.83 ms | 4.40 ms |
| ML-KEM-1024 | decapsulation | 5.20 ms | 4.68 ms |

With Wi-Fi on, in station mode and not connected, the averages were between
0.6% lower and 1.8% higher on the ESP32-S3, and between 3.4% lower and 0.8%
higher on the ESP32-C3. The ESP32-P4 has no radio, and this comparison says
nothing about it: the Wi-Fi of its board is another chip, which did not
answer the board definition used here.

## Memory

Default build: the working memory comes from the internal heap, is taken for
the duration of one call, and is wiped before it is released.

| Parameter set | Operation | Bytes requested | Largest request | Heap consumed |
| --- | --- | --- | --- | --- |
| ML-KEM-512 | key generation | 5,824 | 2,048 | 5,924 |
| ML-KEM-512 | encapsulation | 8,384 | 2,048 | 8,592 |
| ML-KEM-512 | decapsulation | 9,152 | 2,048 | 9,360 |
| ML-KEM-768 | key generation | 10,176 | 4,608 | 10,276 |
| ML-KEM-768 | encapsulation | 13,248 | 4,608 | 13,456 |
| ML-KEM-768 | decapsulation | 14,336 | 4,608 | 14,544 |
| ML-KEM-1024 | key generation | 15,552 | 8,192 | 15,652 |
| ML-KEM-1024 | encapsulation | 19,136 | 8,192 | 19,344 |
| ML-KEM-1024 | decapsulation | 20,704 | 8,192 | 20,912 |

- **Bytes requested** is the most the operation holds at one time. It is
  exactly what mlkem-native declares in its `MLK_TOTAL_ALLOC_*` constants,
  in every run; the firmware checks it.
- **Largest request** is the largest single block, which the heap must have
  in one piece.
- **Heap consumed** is how far the free heap went down: the bytes requested
  plus the overhead of the heap of ESP-IDF, 100 or 208 bytes in all. It is
  the figure to size a program with.

The three columns were the same with every core and on the three chips.

**Stack.** Over the nine operations and the cores, an operation used
4,440 to 4,556 bytes of the stack of its task on the ESP32-S3, 3,892 to
4,064 on the ESP32-C3, and 3,896 to 4,084 on the ESP32-P4. That includes
what a task that does nothing uses, 700 to 764 bytes on the ESP32-S3, 256
to 312 on the ESP32-C3 and 324 to 340 on the ESP32-P4, and does not include
the buffers of the program for keys and ciphertexts. In
`test/build_variants`, tasks with a stack of 8,192 bytes that make key
pairs, encapsulate and decapsulate, one alone and two at once, were left
with at least 3,500 bytes that they never used on the ESP32-S3, 4,000 on
the ESP32-C3 and 3,968 on the ESP32-P4.

## Build options

Set with `build_flags` in `platformio.ini`. They apply to the whole library.

### `-DMLKEM_ESP32_USE_STACK`: working memory on the stack

Nothing is taken from the heap, and the calling task needs this much stack.
On the ESP32-S3:

| Parameter set | Operation | Core 2.0.17 | Core 3.3.12 | Core 4.0.0 |
| --- | --- | --- | --- | --- |
| ML-KEM-512 | key generation | 10,380 | 10,396 | 10,348 |
| ML-KEM-512 | encapsulation | 13,020 | 12,952 | 12,952 |
| ML-KEM-512 | decapsulation | 13,724 | 13,640 | 13,640 |
| ML-KEM-768 | key generation | 14,732 | 14,748 | 14,664 |
| ML-KEM-768 | encapsulation | 17,884 | 17,832 | 17,832 |
| ML-KEM-768 | decapsulation | 18,908 | 18,840 | 18,840 |
| ML-KEM-1024 | key generation | 20,108 | 20,124 | 20,040 |
| ML-KEM-1024 | encapsulation | 23,772 | 23,720 | 23,720 |
| ML-KEM-1024 | decapsulation | 25,276 | 25,208 | 25,208 |

On the ESP32-C3:

| Parameter set | Operation | Core 2.0.17 | Core 3.3.12 | Core 4.0.0 |
| --- | --- | --- | --- | --- |
| ML-KEM-512 | key generation | 9,912 | 9,920 | 9,904 |
| ML-KEM-512 | encapsulation | 12,568 | 12,592 | 12,592 |
| ML-KEM-512 | decapsulation | 13,240 | 13,264 | 13,264 |
| ML-KEM-768 | key generation | 14,264 | 14,288 | 14,272 |
| ML-KEM-768 | encapsulation | 17,432 | 17,456 | 17,456 |
| ML-KEM-768 | decapsulation | 18,424 | 18,448 | 18,448 |
| ML-KEM-1024 | key generation | 19,640 | 19,648 | 19,632 |
| ML-KEM-1024 | encapsulation | 23,336 | 23,344 | 23,344 |
| ML-KEM-1024 | decapsulation | 24,808 | 24,816 | 24,816 |

On the ESP32-P4:

| Parameter set | Operation | Core 3.3.12 | Core 4.0.0 |
| --- | --- | --- | --- |
| ML-KEM-512 | key generation | 9,800 | 9,908 |
| ML-KEM-512 | encapsulation | 12,612 | 12,612 |
| ML-KEM-512 | decapsulation | 13,284 | 13,144 |
| ML-KEM-768 | key generation | 14,308 | 14,292 |
| ML-KEM-768 | encapsulation | 17,460 | 17,476 |
| ML-KEM-768 | decapsulation | 18,468 | 18,468 |
| ML-KEM-1024 | key generation | 19,668 | 19,652 |
| ML-KEM-1024 | encapsulation | 23,364 | 23,364 |
| ML-KEM-1024 | decapsulation | 24,836 | 24,836 |

That is the bytes requested of the table above plus the stack of the
default build: about 4,500 on the ESP32-S3, 4,080 to 4,208 on the ESP32-C3
and 3,976 to 4,228 on the ESP32-P4. A task with too little stack crashes
instead of returning an error, so leave a margin. In `test/build_variants`,
tasks with 8,192 bytes plus the working memory of their parameter set
(17,344, 22,528 and 28,896 bytes in all) were left with at least 3,468
bytes never used on the ESP32-S3, 3,936 on the ESP32-C3 and 3,904 on the
ESP32-P4.

The operations were 0.5% to 6% faster than in the default build, on the
three chips.

### `-DMLK_CONFIG_SERIAL_FIPS202_ONLY`: Keccak one at a time

An option of mlkem-native, not of this port. mlkem-native samples the public
matrix with four Keccak computations side by side; with this option it does
them one after another. It is meant for hardware that holds a single Keccak
state, and mlkem-native says to enable it only when you have to, so the
library is built without it.

On the three boards it took about 2,000 bytes less stack, and no more time
on the ESP32-S3 and the ESP32-C3. On the ESP32-S3:

| Parameter set | Operation | Core 2.0.17 | Core 3.3.12 | Core 4.0.0 | Stack, bytes |
| --- | --- | --- | --- | --- | --- |
| ML-KEM-512 | key generation | 3.42 ms | 3.19 ms | 3.51 ms | 2,472 to 2,556 |
| ML-KEM-512 | encapsulation | 3.81 ms | 3.61 ms | 3.96 ms | 2,504 to 2,588 |
| ML-KEM-512 | decapsulation | 4.68 ms | 4.37 ms | 4.76 ms | 2,268 to 2,488 |
| ML-KEM-768 | key generation | 5.31 ms | 4.92 ms | 5.36 ms | 2,232 to 2,300 |
| ML-KEM-768 | encapsulation | 6.02 ms | 5.66 ms | 6.17 ms | 2,248 to 2,332 |
| ML-KEM-768 | decapsulation | 7.26 ms | 6.74 ms | 7.30 ms | 2,216 to 2,284 |
| ML-KEM-1024 | key generation | 8.04 ms | 7.45 ms | 8.12 ms | 2,232 to 2,300 |
| ML-KEM-1024 | encapsulation | 8.88 ms | 8.37 ms | 9.11 ms | 2,248 to 2,332 |
| ML-KEM-1024 | decapsulation | 10.50 ms | 9.78 ms | 10.60 ms | 2,216 to 2,300 |

On the ESP32-C3:

| Parameter set | Operation | Core 2.0.17 | Core 3.3.12 | Core 4.0.0 | Stack, bytes |
| --- | --- | --- | --- | --- | --- |
| ML-KEM-512 | key generation | 4.07 ms | 4.11 ms | 4.45 ms | 2,088 to 2,128 |
| ML-KEM-512 | encapsulation | 4.81 ms | 4.76 ms | 5.13 ms | 2,120 to 2,144 |
| ML-KEM-512 | decapsulation | 6.07 ms | 6.01 ms | 6.43 ms | 2,088 to 2,128 |
| ML-KEM-768 | key generation | 6.56 ms | 6.56 ms | 7.08 ms | 1,848 to 1,904 |
| ML-KEM-768 | encapsulation | 7.66 ms | 7.58 ms | 8.13 ms | 1,864 to 1,888 |
| ML-KEM-768 | decapsulation | 9.40 ms | 9.28 ms | 9.92 ms | 1,832 to 1,872 |
| ML-KEM-1024 | key generation | 10.11 ms | 10.12 ms | 10.88 ms | 1,856 to 1,904 |
| ML-KEM-1024 | encapsulation | 11.40 ms | 11.31 ms | 12.12 ms | 1,864 to 1,888 |
| ML-KEM-1024 | decapsulation | 13.61 ms | 13.48 ms | 14.41 ms | 1,832 to 1,872 |

On the ESP32-P4:

| Parameter set | Operation | Core 3.3.12 | Core 4.0.0 | Stack, bytes |
| --- | --- | --- | --- | --- |
| ML-KEM-512 | key generation | 2.60 ms | 2.44 ms | 1,976 to 2,148 |
| ML-KEM-512 | encapsulation | 2.35 ms | 2.17 ms | 2,024 to 2,148 |
| ML-KEM-512 | decapsulation | 2.35 ms | 2.13 ms | 1,976 to 2,008 |
| ML-KEM-768 | key generation | 3.55 ms | 3.29 ms | 1,876 to 1,908 |
| ML-KEM-768 | encapsulation | 3.44 ms | 3.16 ms | 1,892 to 1,908 |
| ML-KEM-768 | decapsulation | 3.62 ms | 3.27 ms | 1,860 to 1,876 |
| ML-KEM-1024 | key generation | 4.92 ms | 4.51 ms | 1,876 to 1,908 |
| ML-KEM-1024 | encapsulation | 4.87 ms | 4.48 ms | 1,892 to 1,908 |
| ML-KEM-1024 | decapsulation | 5.24 ms | 4.77 ms | 1,860 to 1,876 |

The times are up to 4.5% lower than in the default build on the ESP32-S3
and up to 6.2% lower on the ESP32-C3. On the ESP32-P4 they are between 2.8%
lower and 2.0% higher: there ML-KEM-1024 was slower with the option. The
memory taken from the heap is the same. With the option, the host tests run
the known-answer test, the official test vectors and the tests of the API
(`test/host/run.sh`), and on the three boards `mlkem_test_vectors` passed
with every core.

## Multiplications

mlkem-native is written so that the time an operation takes does not depend
on secret values. That rests on an assumption it states itself: that a
multiplication takes the same time whatever its operands, which is not true
of every processor. This is what was found on these three chips.

**What was measured.** Six small functions of `test/bench_device`, called
1000 times with interrupts off while the cycle counter of the processor is
read, 50 times for each of 18 pairs of operands: zeros, ones, small values,
all bits set, the largest and the most negative 16-bit and 32-bit values,
and the modulus of ML-KEM. The machine code of each function was read from
the firmware that ran, with `test/bench_device/multiplications.py`.

On the ESP32-S3:

| Function | Multiplication | Instructions | Cycles for 1000 calls |
| --- | --- | --- | --- |
| `bench_mul32` | 32 x 32 bits, 32-bit result | `mull` | 22,000 |
| `bench_mul64` | 32 x 32 bits, 64-bit result | `mull`, `muluh` | 25,000 |
| `bench_mul16u` | 16 x 16 bits, unsigned | `mul16u` | 22,000 |
| `bench_mul16s` | 16 x 16 bits, signed | `mul16s` | 22,000 |
| `bench_mac16s` | sum of two signed 16 x 16 products | `mul16s`, `mula.aa.ll` | 29,000 |
| `bench_fqmul` | two coefficients modulo q, as mlkem-native writes it | `mul.aa.ll`, `mul16u`, `mula.aa.ll` | 32,000 (33,000 with GCC 8.4.0) |

On the ESP32-C3, where the only multiplication instructions are `mul` and
`mulhu`:

| Function | Instructions | Cycles for 1000 calls, GCC 14.2.0 and 15.2.0 | With GCC 8.4.0 |
| --- | --- | --- | --- |
| `bench_mul32` | `mul` | 15,001 | 17,001 |
| `bench_mul64` | `mul`, `mulhu` | 20,001 | 24,001 |
| `bench_mul16u` | `mul` | 18,001 | 21,001 |
| `bench_mul16s` | `mul` | 18,001 | 21,001 |
| `bench_mac16s` | `mul`, twice | 22,001 | 26,001 |
| `bench_fqmul` | `mul`, three times | 28,001 | 30,001 |

On the ESP32-P4, with the same two instructions:

| Function | Instructions | Cycles for 1000 calls, core 3.3.12 (GCC 14.2.0) | Core 4.0.0 (GCC 15.2.0) |
| --- | --- | --- | --- |
| `bench_mul32` | `mul` | 14,008 | 14,008 |
| `bench_mul64` | `mul`, `mulhu` | 16,008 | 16,008 |
| `bench_mul16u` | `mul` | 16,008 | 16,008 |
| `bench_mul16s` | `mul` | 16,008 | 16,008 |
| `bench_mac16s` | `mul`, twice | 22,008 | 20,008 |
| `bench_fqmul` | `mul`, three times | 28,008 | 26,008 |

**Result.** For each function, the shortest of the 50 runs took exactly the
same number of cycles for the 18 pairs of operands, in the eighteen firmware
images that ran on the ESP32-S3 and on the ESP32-C3 (three builds with each
of the three cores, on each chip) and in the three that ran on the ESP32-P4
with core 4.0.0. Since a run is 1000 calls with the same operands, a
multiplication that took one cycle more for some operands would have shown
as 1000 cycles more. On the ESP32-S3 the longest run of a pair was up to
5.3% longer than the shortest; the comparison uses the shortest, the run
that was disturbed least. On the ESP32-C3 the 50 runs of every pair took the
same number of cycles. On the ESP32-P4 the longest was up to 0.3% longer.

**On the ESP32-P4 with core 3.3.12 the shortest runs were not all equal.**
In its three firmware images, for one to five of the six functions, the
shortest run of some pairs was 1 to 4 cycles longer than that of others:

| Build | Functions | Shortest run of a pair, cycles for 1000 calls |
| --- | --- | --- |
| default | `bench_fqmul` | 28,008 or 28,010 |
| Keccak one at a time | `bench_mul32` | 14,008 to 14,012 |
| | `bench_mul64`, `bench_mul16u`, `bench_mul16s` | 16,008 to 16,012 |
| | `bench_fqmul` | 28,008 or 28,010 |
| working memory on the stack | `bench_mul16u`, `bench_mul16s` | 16,008 to 16,011 |

For those functions the firmware prints `THE NUMBER OF CYCLES DEPENDS ON
THE OPERANDS`, because it asks for the same number exactly. Each firmware
was run a second time, and the differences were there again. For
`bench_fqmul` in the default build they fell on the same pairs both times,
the last eight of the list. For the others they moved: between the two
runs, the shortest run of a pair was the same number for 8 to 17 of the 18
pairs, depending on the function, and `bench_mul16s` with Keccak one at a
time came out equal for every pair the second time.

A difference of 1 to 4 cycles in 1000 calls is not a multiplication that
takes longer for some operands: since every call of a run has the same
operands, that would be 1000 cycles or more. It is something that happens a
few times in a run, not in each call. What it is was not found. So on this
chip, with this core, the measurement shows that no multiplication measured
takes a whole cycle more for any of the 18 pairs, and it also shows a
variation of a few cycles in a run that the other chips, and this one with
core 4.0.0, did not have.

**What the library uses.** `test/bench_device/multiplications.py` reads the
machine code of the library as it was linked into each of those firmware
images. It calls no arithmetic routine of the compiler's runtime in any of
them.

- On the ESP32-S3, with the three compilers, its multiplications are
  `mull`, `muluh`, `mul16u`, `mul.aa.ll` and `mula.aa.ll`, each of which is
  in one of the functions measured, and there is no division instruction.
- On the ESP32-C3, with the three compilers, its multiplications are `mul`
  and `mulhu`, each of which is in one of the functions measured. There are
  also the division instructions `divu` and `remu`, which on many
  processors take a time that depends on the operands, and whose time was
  not measured. They divide values that are public: the length of an output
  by the rate of SHAKE-256, in the builds that run Keccak four at a time;
  and the index of an entry of the public matrix by its rank, with GCC
  8.4.0 and in the builds that run Keccak one at a time.
- On the ESP32-P4, with its two compilers, the multiplications and the
  divisions are the same as on the ESP32-C3. With core 4.0.0 the compiler
  may also use the bit-manipulation instructions of this chip
  (`-march=rv32imafcb...`, where core 3.3.12 has `rv32imafc...`), and the
  library then has `andn`, `sh1add`, `sh2add`, `sh3add`, `sext.h`, `bset`,
  `bseti` and `minu`, which no build for the ESP32-C3 has.
  `test/bench_device` does not measure those instructions, and nothing
  here says how long they take.

**What this is worth.** It is a measurement, not a proof: 18 pairs of
operands on one chip of each kind, with two or three compilers and the
options above. It says nothing about another chip, another compiler or other
options.

The ESP32 has the same instructions in its builds as the ESP32-S3, and has
not been measured.

## Key storage in NVS

`test/nvs_device`, driven by `reboots.py`, on the default `nvs` partition of
the core, 20 KB.

**The functions.** The 20 checks passed with every core on the three boards:
save, load, replace, a record of another parameter set, erase, and a save
that does not fit. A save asks for the entries of its record plus the page
that NVS keeps in reserve: 229 free entries for a secret key of ML-KEM-1024.
The test fills NVS until fewer are free, 226 to 228 in these runs; the save
was then refused with `NO_SPACE`, and the key pair stored before still
loaded.

**Resets in the middle of a save.** The firmware replaces a seed record and
a secret-key record of ML-KEM-1024 in turn, with two key pairs, A and B,
while the script resets the board 100 times at random moments. After every
reset each record must hold A or B, with the public key and the whole secret
key compared byte by byte.

On the ESP32-S3:

| Arduino core | Saves completed between the resets | Seed record: A / B | Secret-key record: A / B |
| --- | --- | --- | --- |
| 2.0.17 | 369 | 46 / 54 | 57 / 43 |
| 3.3.12 | 400 | 52 / 48 | 57 / 43 |
| 4.0.0 | 340 | 49 / 51 | 51 / 49 |

No start, of the 100 of each run, found a record missing, damaged or mixed.
The saves confirmed before and after the hundred resets were found exactly
as saved.

On the ESP32-C3:

| Arduino core | Saves completed between the resets | Seed record: A / B | Secret-key record: A / B |
| --- | --- | --- | --- |
| 2.0.17 | 799 | 52 / 48 | 47 / 53 |
| 3.3.12 | 808 | 55 / 45 | 44 / 56 |
| 4.0.0 | the run stopped at its fourth reset | | |

With the cores 2.0.17 and 3.3.12 the result was the same as on the ESP32-S3.
With core 4.0.0 the fourth reset left no secret-key record: `loadKeypair()`
answered `NOT_FOUND`, and the previous key pair and the new one were both
gone.

On the ESP32-P4:

| Arduino core | Saves completed between the resets | Seed record: A / B | Secret-key record: A / B |
| --- | --- | --- | --- |
| 3.3.12 | 606 | 45 / 55 | 53 / 47 |
| 4.0.0 | the run stopped after its 80th reset | | |

With core 3.3.12 the result was the same as on the other two boards. With
core 4.0.0 the run stopped in a way not seen on them. No start had found a
record missing, but the second save after the 80th reset was refused:
`saveKeypair()` answered `WRITE_FAILED`, and the secret-key record was gone
from then on, the previous key pair and the new one.

The two losses have different causes, and each has its own part below.

**A reset can lose a record with the cores 3.3.12 and 4.0.0, because of what
NVS does when it starts.** The test was repeated on the ESP32-C3 to find out
why. No record was ever found damaged
or mixed; these were lost, and stayed lost after another reset:

| Arduino core | ESP-IDF | `nvs` partition | Resets | Records lost |
| --- | --- | --- | --- | --- |
| 2.0.17 | v4.4.7 | as the procedure leaves it | 500 | none |
| 3.3.12 | v5.5.5 | as the procedure leaves it | 126 | 1, a secret key |
| 4.0.0 | v6.1.1 | as the procedure leaves it | 124 | 2, a secret key and a seed |
| 4.0.0 | v6.1.1 | erased before the run | 980 | none |

"As the procedure leaves it" is with what Wi-Fi stores in NVS when
`test/bench_device` turns it on, about 70 entries of the oldest page. What
else the partition holds changes where the records fall in its pages, and
with that how often the loss happens.

The cause is in NVS, the storage of ESP-IDF, and not in the chip. NVS keeps
a value like these as pieces of data and an index. To replace it, it writes
the pieces of the new value, then the new index, and only then erases the
old ones. When NVS starts, if the last thing written to the page it was
filling is a piece of data, it takes that piece for the second copy of an
item and erases the first piece of data with the same key in the page,
without looking at which version of the value it belongs to
(`Page::mLoadEntryTable` in `nvs_page.cpp`, under "check that last item is
not duplicate"). So if the reset comes after a piece of the new value has
been written and before the next write to that page, and the old value has a
piece in the same page, the piece erased is that of the old value, which
was whole. NVS then discards the new piece, which has no index, and the old
value, which lacks a piece.

The image of the partition read after the loss with core 3.3.12 shows it: in
the page being filled, the old secret-key record, whole and erased, and
after it the first piece of the new one, erased as well. ESP-IDF v5.5.5 and
v6.1.1 have that code. In v4.4.7 the same check does not find the old piece,
because it searches in another way.

Espressif has a report of this fault,
[issue 19212 of ESP-IDF](https://github.com/espressif/esp-idf/issues/19212),
opened in October 2026 by someone else. It finds the fault in v4.4.8,
v5.0.7, v5.1.4, v5.2.2, v5.3 and every later version, and proposes a change
of one line
([pull request 19376](https://github.com/espressif/esp-idf/pull/19376)). On
10 December 2026 that change had not been merged, so no version of ESP-IDF
or of the Arduino core had it.

It was seen on the ESP32-C3, and the code is the same for every chip: the
300 resets on the ESP32-S3 did not meet it.

What it means for a program is in the README, under "Key storage in NVS".

**On the ESP32-P4, a reset cut the erase of a flash page short, and a record
was lost for that.** The test was repeated on the ESP32-P4:

| Arduino core | ESP-IDF | Resets | Saves refused, with the record lost |
| --- | --- | --- | --- |
| 3.3.12 | v5.5.5 | 442, in five runs | 1, of a secret key, after reset 42 of the fifth run |
| 4.0.0 | v6.1.1 | 80, in one run | 1, of a secret key |

Both times the save refused was the second after a reset and the answer was
`WRITE_FAILED`. The image of the partition, read right after, showed the
same both times: the index of the new value written, one of its pieces of
data marked as erased, and the old value erased.

The cause is in the flash of this board and in what NVS takes for granted:

- NVS reuses a page of flash by erasing it, which took 53 to 79 ms on this
  board.
- **A reset that comes during that erase can leave it unfinished.** A sketch
  that programs and erases one sector of an unused partition, without end,
  was reset 400 times at random moments. In 45 of the 401 starts the sector
  was neither erased nor holding what had been programmed: in 24, more than
  64 of its 4096 bytes were not 0xff; in 17, between 1 and 64; and in 4 the
  first read gave 0xff for every byte and one of the next seven did not. In
  43 of the 45, bytes changed from one read to the next.
- When NVS starts, it reads once a page whose header is blank, and if every
  byte is 0xff it takes the page for empty and writes to it later without
  erasing it again (`Page::load` in `nvs_page.cpp`). A page whose erase was
  cut near its end can pass that check.
- When NVS reads a piece of data that does not match its checksum, it erases
  the piece and answers that the value does not exist
  (`Page::readVariableLengthItemData`). `saveKeypair()` and `saveSeed()` read
  back what they have stored, and by then NVS has already erased the old
  value. So the save fails with `WRITE_FAILED`, and nothing is left.

This was then seen step by step, with a sketch that replaces a blob of 78
bytes and one of 3182 in turn through the NVS functions, as the test
firmware does through the library. It makes again every read that NVS
makes of the flash, to see whether it repeats, and reads the five pages
three times when it starts. It was reset 346 times at random moments, with
core 3.3.12:

- In 26 of the 347 starts, a read that NVS made of one of its pages did not
  give the same bytes when it was made again. Twelve times a page was found
  with a header that was neither blank nor valid, and 20 times with a blank
  header and 2 to 394 bytes that were not 0xff; in all of those, bytes
  changed from one read to the next.
- Reset 346 came while NVS was erasing a page. At the next start the page
  read as 0xff in every byte, three times over. NVS used it as it was. The
  second save put the first 576 bytes of the new value there. When the
  value was read back, one bit of those 576 bytes was 0 where a 1 had been
  written, NVS erased the piece, and the value was gone: `nvs_get_blob`
  answered `ESP_ERR_NVS_NOT_FOUND`. The image read afterwards still has
  that bit wrong.
- Two other starts found no blob of 3182 bytes. They were not looked into.

A page that has been through this stays unreliable until it is erased
again. An hour after the loss with core 3.3.12, with no reset in the
session, the first save of a secret key was refused in the same way: one of
its two pieces had gone to the page that had lost the record, which NVS had
not erased since.

Reading the flash was checked apart: 8.1 million reads of 32 bytes of a
part of the program, which does not change, and 2.5 million of what had
just been programmed in a sector erased in the same session. None was
wrong.

Why the erase stops was not found out: whether the flash chip loses its
power while the ESP32-P4 is in reset, or is reset with it. The reset line
was held for 100 ms, longer than an erase takes, so a flash chip that went
on by itself would have finished.

**What this says about the other boards, and about power cuts.** On the
ESP32-S3 and on the ESP32-C3 no save was ever refused, in 300 and in more
than 2,000 resets. Whether a reset stops an erase on those boards was not
checked with the sketch: they were no longer connected when it was
written. On any board, a power cut does to an erase what the reset
did on the ESP32-P4, and a power cut can also leave a page half written.
Cutting the power needs hardware that was not available, and has not been
tested.

**From one core to another.** On the ESP32-S3, a seed record and a
secret-key record saved by
the firmware built with one core loaded, byte for byte, with the firmware
built with each of the other two: the six combinations of the three cores.
This is not a step of the procedure: the firmware of `test/nvs_device` built
with one core was uploaded over the records that the firmware built with
another had left, and it said which identity it found in them.

The example `mlkem_nvs_storage`, which keeps the seed of an ML-KEM-768 key
pair, generated and stored it in 8 ms and loaded it in 6 to 7 ms on the
ESP32-S3. On the ESP32-C3 it took 8 to 10 ms to generate and store it, and
8 ms to load it; on the ESP32-P4, 6 ms and 3 ms.

## The rest of the procedure

The results were the same on the three boards; the ESP32-P4 ran the two
columns on the right only:

| Test | Core 2.0.17 | Core 3.3.12 | Core 4.0.0 |
| --- | --- | --- | --- |
| `test/build_variants`, working memory on the heap | 6 passed | 6 passed | 6 passed |
| `test/build_variants`, working memory on the stack | 6 passed | 6 passed | 6 passed |
| `test/bench_device`, the three builds | all checks passed | all checks passed | all checks passed |
| `test/coexist_mldsa` | 10 passed | 10 passed | 10 passed |
| `mlkem_test_vectors` from the installed ZIP | passed | passed | passed |
| the same with `MLKEM_ESP32_USE_STACK` | passed | passed | passed |
| the same with `MLK_CONFIG_SERIAL_FIPS202_ONLY` | passed | passed | passed |
| The other five examples, from the installed ZIP | 5 completed | 5 completed | 5 completed |

An example is completed when it ends with the line that says it did what it
describes.

`mlkem_test_vectors` gave, in its nine runs on the ESP32-S3, its nine on the
ESP32-C3 and its six on the ESP32-P4, the SHA-256 that mlkem-native
publishes for the known-answer test of each parameter set:

```
ML-KEM-512   0a2d61707a68c0cac7b2a5005def19994e4e2a25cf8dc512b1254cbaa25473c0
ML-KEM-768   8cff42556667edbd0fec7d0b2666d7710d80db71b684f8b4852a37ece2a4c844
ML-KEM-1024  f9c6e424f4593cca818493cfe2424178ed0caa2a3945dc1a57cbb5d99e18ad2d
```

and passed its 51 NIST ACVP cases, with none failed or omitted. The three
known-answer tests take 6 to 7 seconds in all on the ESP32-S3, 8 to 9 on the
ESP32-C3 and 3.2 to 3.4 on the ESP32-P4. Of the stack of its test task,
this much was never used:

| Chip | Build | Stack of the task | Core 2.0.17 | Core 3.3.12 | Core 4.0.0 |
| --- | --- | --- | --- | --- | --- |
| ESP32-S3 | default | 8,192 | 3,112 | 3,348 | 3,340 |
| ESP32-S3 | `MLKEM_ESP32_USE_STACK` | 32,768 | 6,964 | 7,192 | 7,172 |
| ESP32-S3 | `MLK_CONFIG_SERIAL_FIPS202_ONLY` | 8,192 | 5,080 | 5,316 | 5,292 |
| ESP32-C3 | default | 8,192 | 3,592 | 3,792 | 3,756 |
| ESP32-C3 | `MLKEM_ESP32_USE_STACK` | 32,768 | 7,400 | 7,600 | 7,564 |
| ESP32-C3 | `MLK_CONFIG_SERIAL_FIPS202_ONLY` | 8,192 | 5,544 | 5,696 | 5,676 |
| ESP32-P4 | default | 8,192 | not run | 3,760 | 3,716 |
| ESP32-P4 | `MLKEM_ESP32_USE_STACK` | 32,768 | not run | 7,568 | 7,524 |
| ESP32-P4 | `MLK_CONFIG_SERIAL_FIPS202_ONLY` | 8,192 | not run | 5,664 | 5,636 |

## The entropy source of the ESP32-P4

This is not a step of the procedure. The README tells a program that keeps
the radio off to call `bootloader_random_enable()` before it generates a
key pair or encapsulates. The ESP32-P4 has no radio, and the ESP-IDF
documentation for that chip, for v5.5.5 and for v6.1.1, says that "the
non-RF internal entropy source (SAR ADC) is kept enabled by default at the
time of application startup". If that were so, the call would not be needed
there.

A sketch that reads, in the first statement of `setup()`, the settings that
`bootloader_random_enable()` and `bootloader_random_disable()` change found
them off, in three starts with each of the two cores: the timer of the SAR
ADC (`ADC.ctrl2.timer_en`) and, on this revision of the chip, the sampling,
the timer and the clock of its random number generator (`LP_TRNG`). After
`bootloader_random_enable()` all four were on, and after
`bootloader_random_disable()` off again. It agrees with the code of the
bootloader of ESP-IDF v5.5.5 and v6.1.1, which turns the source off before
it starts the program (`bootloader_random_disable()` in
`bootloader_utility.c`).

So on the ESP32-P4 a program has to call `bootloader_random_enable()`, as
on the other chips with the radio off. The examples and the test firmware
do, at the start of `setup()`. Whether the numbers are random with the
source on was not measured, here or on the other chips.

## Reproducing

`docs/device-test.md` is the procedure. Its steps were run with each of the
three cores on the ESP32-S3 and on the ESP32-C3, and with the cores 3.3.12
and 4.0.0 on the ESP32-P4.

On the ESP32-P4, steps 2 to 5 were built with arduino-cli, as step 6 is on
every board. For each project of `test/`, a sketch folder named after it
held a copy of its `src/main.cpp`, unchanged, and a `.ino` file with one
comment line. The library came from the repository, and the `-D` flags that
the project's `platformio.ini` gives to each build went in the two
properties that step 6 of the procedure uses. For the first of the three
builds of `test/bench_device`:

```sh
fqbn=esp32:esp32:esp32p4:ChipVariant=postv3
mkdir -p /tmp/p4/bench_device
cp test/bench_device/src/main.cpp /tmp/p4/bench_device/
echo '// The program is main.cpp.' > /tmp/p4/bench_device/bench_device.ino
arduino-cli compile --fqbn $fqbn --warnings all --library . \
  --build-property compiler.cpp.extra_flags=-DMLKEM_ESP32_ALLOC_STATS \
  --build-property compiler.c.extra_flags=-DMLKEM_ESP32_ALLOC_STATS \
  --build-path /tmp/p4/build /tmp/p4/bench_device
arduino-cli upload -p /dev/ttyACM0 --fqbn $fqbn --input-dir /tmp/p4/build
```

`ChipVariant=postv3` is for an ESP32-P4 of revision v3.0 or later.
`test/coexist_mldsa` needs a second `--library`, with the folder of
mldsa-esp32. `test/nvs_device/reboots.py` runs as the procedure says.
`test/bench_device/multiplications.py` wants the library as an archive, and
arduino-cli leaves its object files loose under `libraries/` in the build
folder: they were put in one with the `ar` of the toolchain
(`riscv32-esp-elf-ar rcs libmlkem-esp32.a` and the object files), and the
firmware is `bench_device.ino.elf` in the same folder.
