# Measurements

What the procedure of `docs/device-test.md` found on a real board: the time
and the memory of each operation, how long the multiplications take, and the
results of the tests that need a board. Every figure comes from what the
board printed during that run; those files are not kept in the repository.
Nothing is taken from the figures of another project.

## Setup

- Board: one with an ESP32-S3 (chip revision v0.2), two cores at 240 MHz,
  16 MB of flash and 8 MB of PSRAM, which these builds do not enable. It is
  connected through the USB port of the chip, so the firmware was built with
  `-DARDUINO_USB_MODE=1 -DARDUINO_USB_CDC_ON_BOOT=1`.
- Everything was run three times, once with each generation of the Arduino
  core for the ESP32:

  | Arduino core | ESP-IDF | Compiler | `espressif32` platform |
  | --- | --- | --- | --- |
  | 2.0.17 | v4.4.7 | GCC 8.4.0 | 6.13.0 |
  | 3.3.12 | v5.5.5 | GCC 14.2.0 | 8.0.0 |
  | 4.0.0 | v6.1.1 | GCC 15.2.0 | 9.0.0 |

  with the build options of PlatformIO and of arduino-cli as they come:
  optimized for size.
- Library: version 0.1.0 before its release, the sources of the commit that
  adds this document, with mlkem-native v2.1.0.
- Date: 9 December 2026.

**Only this board has been measured.** The library compiles for the ESP32
and for the ESP32-C3, and CI builds every firmware for them, but none of
them has run on either chip: nothing below says how long an operation takes
there, how much stack it uses, or how their processors multiply.

## Time

`test/bench_device`, default build. Each operation runs 20 times, alone, in
a task of its own, with the radio off. The table gives the average; the
shortest run was never more than 1.3% below it.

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

With Wi-Fi on, in station mode and not connected, the averages were between
0.6% lower and 1.8% higher.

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

The three columns were the same with the three cores.

**Stack.** An operation used 4,440 to 4,556 bytes of the stack of its task,
over the nine operations and the three cores. That includes the 700 to 764
bytes that a task that does nothing uses, and does not include the buffers
of the program for keys and ciphertexts. In `test/build_variants`, tasks
with a stack of 8,192 bytes that make key pairs, encapsulate and
decapsulate, one alone and two at once, were left with at least 3,500 bytes
that they never used.

## Build options

Set with `build_flags` in `platformio.ini`. They apply to the whole library.

### `-DMLKEM_ESP32_USE_STACK`: working memory on the stack

Nothing is taken from the heap, and the calling task needs this much stack:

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

That is the bytes requested of the table above plus about 4,500, the stack
of the default build. A task with too little stack crashes instead of
returning an error, so leave a margin. In `test/build_variants`, tasks with
8,192 bytes plus the working memory of their parameter set (17,344, 22,528
and 28,896 bytes in all) were left with at least 3,468 bytes never used.

The operations were 0.5% to 6% faster than in the default build.

### `-DMLK_CONFIG_SERIAL_FIPS202_ONLY`: Keccak one at a time

An option of mlkem-native, not of this port. mlkem-native samples the public
matrix with four Keccak computations side by side; with this option it does
them one after another. It is meant for hardware that holds a single Keccak
state, and mlkem-native says to enable it only when you have to, so the
library is built without it.

On this board it took about 2,000 bytes less stack and no more time:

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

The times are up to 4.5% lower than in the default build, and the memory
taken from the heap is the same. With the option, the host tests run the
known-answer test, the official test vectors and the tests of the API
(`test/host/run.sh`), and on the board `mlkem_test_vectors` passed with the
three cores.

## Multiplications

mlkem-native is written so that the time an operation takes does not depend
on secret values. That rests on an assumption it states itself: that a
multiplication takes the same time whatever its operands, which is not true
of every processor. This is what was found on this chip.

**What was measured.** Six small functions of `test/bench_device`, called
1000 times with interrupts off while the cycle counter of the processor is
read, 50 times for each of 18 pairs of operands: zeros, ones, small values,
all bits set, the largest and the most negative 16-bit and 32-bit values,
and the modulus of ML-KEM. The machine code of each function was read from
the firmware that ran, with `test/bench_device/multiplications.py`:

| Function | Multiplication | Instructions, ESP32-S3 | Cycles for 1000 calls |
| --- | --- | --- | --- |
| `bench_mul32` | 32 x 32 bits, 32-bit result | `mull` | 22,000 |
| `bench_mul64` | 32 x 32 bits, 64-bit result | `mull`, `muluh` | 25,000 |
| `bench_mul16u` | 16 x 16 bits, unsigned | `mul16u` | 22,000 |
| `bench_mul16s` | 16 x 16 bits, signed | `mul16s` | 22,000 |
| `bench_mac16s` | sum of two signed 16 x 16 products | `mul16s`, `mula.aa.ll` | 29,000 |
| `bench_fqmul` | two coefficients modulo q, as mlkem-native writes it | `mul.aa.ll`, `mul16u`, `mula.aa.ll` | 32,000 (33,000 with GCC 8.4.0) |

**Result.** For each function, the shortest of the 50 runs took exactly the
same number of cycles for the 18 pairs of operands. That was so in the nine
firmware images that ran: three builds with each of the three cores. Since
a run is 1000 calls with the same operands, a difference of one cycle
between two pairs would have shown as 1000. The longest run of a pair was
up to 5.3% longer than the shortest; the comparison uses the shortest, the
run that was disturbed least.

**What the library uses.** `test/bench_device/multiplications.py` reads the
machine code of the library as it was linked into each of those firmware
images. With the three compilers, its multiplications are `mull`, `muluh`,
`mul16u`, `mul.aa.ll` and `mula.aa.ll`, each of which is in one of the
functions measured; there is no division instruction, and no call to an
arithmetic routine of the compiler's runtime.

**What this is worth.** It is a measurement, not a proof: 18 pairs of
operands on one chip, with three compilers and the options above. It says
nothing about another chip, another compiler or other options.

The ESP32 has the same instructions in its builds, and has not been
measured. The ESP32-C3 is a different processor: its builds use `mul` and
`mulhu`, and also the division instructions `divu` and `remu`, which on
many processors take a time that depends on the operands. They divide
values that are public: the length of an output by the rate of SHAKE-256,
with every compiler, and with GCC 8.4.0 also the index of an entry of the
public matrix by its rank. None of that has run on a board.

## Key storage in NVS

`test/nvs_device`, driven by `reboots.py`, on the default `nvs` partition of
the core, 20 KB.

**The functions.** The 20 checks passed with the three cores: save, load,
replace, a record of another parameter set, erase, and a save that does not
fit. A save asks for the entries of its record plus the page that NVS keeps
in reserve: 229 free entries for a secret key of ML-KEM-1024. The test fills
NVS until fewer are free, 226 to 228 in these runs; the save was then
refused with `NO_SPACE`, and the key pair stored before still loaded.

**Resets in the middle of a save.** The firmware replaces a seed record and
a secret-key record of ML-KEM-1024 in turn, with two key pairs, A and B,
while the script resets the board 100 times at random moments. After every
reset each record must hold A or B, with the public key and the whole secret
key compared byte by byte.

| Arduino core | Saves completed between the resets | Seed record: A / B | Secret-key record: A / B |
| --- | --- | --- | --- |
| 2.0.17 | 369 | 46 / 54 | 57 / 43 |
| 3.3.12 | 400 | 52 / 48 | 57 / 43 |
| 4.0.0 | 340 | 49 / 51 | 51 / 49 |

No start, of the 100 of each run, found a record missing, damaged or mixed.
The saves confirmed before and after the hundred resets were found exactly
as saved.

**This shows what resets do, not what power cuts do.** A reset stops the
program between two operations on the flash, but the flash chip stays
powered and finishes the page it is writing. A power cut can leave a page
half written. Cutting the power needs hardware that was not available, and
has not been tested.

**From one core to another.** A seed record and a secret-key record saved by
the firmware built with one core loaded, byte for byte, with the firmware
built with each of the other two: the six combinations of the three cores.
This is not a step of the procedure: the firmware of `test/nvs_device` built
with one core was uploaded over the records that the firmware built with
another had left, and it said which identity it found in them.

The example `mlkem_nvs_storage`, which keeps the seed of an ML-KEM-768 key
pair, generated and stored it in 8 ms and loaded it in 6 to 7 ms.

## The rest of the procedure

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

`mlkem_test_vectors` gave, in its nine runs, the SHA-256 that mlkem-native
publishes for the known-answer test of each parameter set:

```
ML-KEM-512   0a2d61707a68c0cac7b2a5005def19994e4e2a25cf8dc512b1254cbaa25473c0
ML-KEM-768   8cff42556667edbd0fec7d0b2666d7710d80db71b684f8b4852a37ece2a4c844
ML-KEM-1024  f9c6e424f4593cca818493cfe2424178ed0caa2a3945dc1a57cbb5d99e18ad2d
```

and passed its 51 NIST ACVP cases, with none failed or omitted. The three
known-answer tests take 6 to 7 seconds in all. Of the stack of its test
task, this much was never used:

| Build | Stack of the task | Core 2.0.17 | Core 3.3.12 | Core 4.0.0 |
| --- | --- | --- | --- | --- |
| default | 8,192 | 3,112 | 3,348 | 3,340 |
| `MLKEM_ESP32_USE_STACK` | 32,768 | 6,964 | 7,192 | 7,172 |
| `MLK_CONFIG_SERIAL_FIPS202_ONLY` | 8,192 | 5,080 | 5,316 | 5,292 |

## Reproducing

`docs/device-test.md` is the procedure. Its steps were run with each of the
three cores.
