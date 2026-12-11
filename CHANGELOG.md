# Changelog

Changes to the mlkem library for ESP32, newest first.

## 0.2.0 - 2026-12-11

- Moved the unmodified mlkem-native sources into `src/mlkem-native/` and
  the integration notes and checksum manifest into `upstream/`. Existing
  Arduino and PlatformIO include paths still work.
- NVS loads now report `CANNOT_OPEN` for namespace access errors and
  `READ_FAILED` for failed reads. The storage example creates a key only
  on `NOT_FOUND`. Erasing a key in a missing namespace no longer creates it.
- Reject invalid record sizes before allocating memory and check for entries
  of the wrong NVS type before reporting a missing key.
- Reduced the peak size of the NVS classes' own buffers from 6,350 to
  3,246 bytes. The on-flash format is unchanged.
- Synchronized the optional allocation counters across tasks.
- Added host and ESP32 regression tests for NVS errors, public key loading
  and concurrent allocation accounting.

## 0.1.0 - 2026-12-10

First release: ML-KEM (FIPS 203) for ESP32 as an Arduino / PlatformIO
library, built on mlkem-native v2.1.0.

It has run on an ESP32-S3 and on an ESP32-C3, with the Arduino cores
2.0.17, 3.3.12 and 4.0.0, and on an ESP32-P4, with the cores 3.3.12 and
4.0.0. For the ESP32 it is compiled, and has not run on a board.

### The library

- The cryptographic core is mlkem-native v2.1.0, vendored without
  modification. `UPSTREAM.md` records the exact revision,
  `scripts/update_mlkem_native.sh` imports it, and
  `scripts/check_upstream.sh` verifies that the vendored files are
  untouched.
- ML-KEM-512, ML-KEM-768 and ML-KEM-1024 in one library, with a single copy
  of the code they share. A program carries only the parameter sets it
  uses.
- The classes `MLKEM512`, `MLKEM768` and `MLKEM1024` offer
  `generateKeypair`, `generateKeypairFromSeed`, `encapsulate`, `decapsulate`,
  `checkPublicKey`, `checkSecretKey`, `publicKeyFromSecretKey` and
  `secureZero`. They forward to a C API, `mlkem_esp32.h`, with one function
  per parameter set and operation. `mlkem_native_all.h` declares
  mlkem-native's own C API for the three parameter sets.
- Two rules on top of mlkem-native's: every input comes with its length,
  and a wrong length returns `MLKEM_ESP32_ERR_INVALID_LENGTH` before any
  memory or randomness is asked for; and when an operation fails, all its
  outputs are zero.
- Random source: `esp_fill_random()` by default, or one registered with
  `mlkem::setRandomSource()` (`mlkem_esp32_set_rng()` in C). The library
  turns no entropy source on: that is for the program to do.
- Working memory from the internal heap, wiped before it is released.
  `-DMLKEM_ESP32_USE_STACK` keeps it on the stack of the calling task, and
  `-DMLKEM_ESP32_ALLOC_STATS` adds counters for measurements. mlkem-native's
  option `-DMLK_CONFIG_SERIAL_FIPS202_ONLY` is off, as it is upstream, and
  is tested.
- Key storage in NVS. The classes `MLKEM512_NVS`, `MLKEM768_NVS` and
  `MLKEM1024_NVS` offer `generateAndSave`, `saveSeed`, `saveKeypair`,
  `loadKeypair`, `loadPublicKey`, `hasKeypair` and `eraseKeypair`, with an
  optional `mlkem::NvsError` that tells why a call failed. A namespace
  holds one record with a CRC-32: the 64-byte seed, or the secret key for a
  key pair that has no seed. The public key is not stored. `saveKeypair`
  stores a pair only after checking that the public key is the one the
  secret key carries and that the pair encapsulates and decapsulates. The
  free NVS entries are checked before writing. `docs/nvs-format.md`
  describes the record.
- Six example sketches: `mlkem_simple`, `mlkem_demo_arduino`,
  `mlkem_encrypt_message` (HKDF-SHA256 and AES-256-GCM on the shared
  secret), `mlkem_nvs_storage`, `mlkem_random_source` (the entropy source of
  the hardware generator, a source of the program's own registered as the
  random source, and what the library does when the source fails) and
  `mlkem_test_vectors`. Every one turns the entropy source on with
  `bootloader_random_enable()` before anything else, and the ones that
  print from a task of their own create it on the processor core the sketch
  runs on.
- `mlkem_test_vectors` is a self-test that runs on the board through the
  public API. It follows the procedure of mlkem-native's known-answer test,
  `gen_KAT.c`, for the three parameter sets, and the SHA-256 of the text it
  produces must be the one mlkem-native publishes; and it runs 51 of the 501
  NIST ACVP cases, the first of each outcome in each of the 30 groups.
- The library and the examples compile for ESP32, ESP32-S3 and ESP32-C3
  with the three generations of the Arduino core for the ESP32 that are in
  use, 2.0.17, 3.3 and 4.0.0. `mlkem_encrypt_message` takes HMAC and AES-GCM
  from the Mbed TLS of the core through `symmetric.cpp`, which uses
  `mbedtls/md.h` and `mbedtls/gcm.h` where they exist and the PSA Crypto API
  in the core 4.0, where Mbed TLS 4 offers nothing else.
- The release ZIP, for "Add .ZIP Library" of the Arduino IDE, and the
  PlatformIO package hold the same files: the sources, the examples, the
  manifests, the licences, `README.md`, `CHANGELOG.md` and `UPSTREAM.md`.

### Tests on a PC

- `test/host/run.sh` runs mlkem-native's own known-answer, functional and
  unit tests, unmodified, for the three parameter sets, and
  `test/host/clean_copy.sh` runs everything from a clean copy of the
  repository, without network.
- The official test vectors, through the API: the 501 cases of NIST
  ACVP-Server v1.1.0.44 and the 1725 cases of Wycheproof. Every case is
  executed, none is omitted, and the calls to each function are counted. The
  192 Wycheproof cases with an input of the wrong length are rejected by the
  library itself, with `MLKEM_ESP32_ERR_INVALID_LENGTH`.
  `scripts/gen_acvp_vectors.py` and `scripts/gen_wycheproof_vectors.py`
  turn the vector files into C headers.
- `scripts/pinned.py`: the files the tests take from outside the repository
  (the vectors and kyber-py), each pinned to a revision and to a SHA-256 in
  `scripts/pinned.sha256`.
- Tests of the port, each through the classes and through the C API: a
  round trip; a link check that the unused parameter sets are left out; the
  rules of the API; every allocation and every request for randomness
  failing in turn, with the working memory of each operation checked
  against mlkem-native's `MLK_TOTAL_ALLOC_*` constants; registration and
  replacement of the random source; the machine code of a wipe done with
  `secureZero()`; interoperability in both directions with kyber-py, an
  independent implementation; two threads under ThreadSanitizer; and the
  symbols the library defines and leaves undefined.
- Tests of the NVS classes, against stand-ins for the `Preferences` library
  and for the ESP32 heap: every save and erase cut off at each of its
  storage operations, damaged records, and failures of storage, memory and
  randomness.
- A test of the self-test sketch, built from the files of the sketch: its
  text is compared byte by byte with the output of `gen_KAT.c`, it is made
  to stop at every point where it can fail, and copies with one bit of
  their data changed must fail. `scripts/gen_kat_header.py` and
  `scripts/gen_acvp_vectors.py --subset` generate its two data headers.
- The tests that depend on how the library is compiled run four times: with
  the working memory on the heap, on the stack, with
  `MLK_CONFIG_SERIAL_FIPS202_ONLY`, and as a 32-bit program.
- The self-tests of the two scripts that judge the tests on a board,
  `reboots.py` and `multiplications.py`.

### Firmware, package and checks of the sources

- Firmware for the tests on a board: `test/build_variants`,
  `test/bench_device`, `test/nvs_device` with `reboots.py`, which resets the
  board in the middle of a save and checks what loads afterwards, and
  `test/coexist_mldsa`, which uses this library and mldsa-esp32 in one
  program. `test/build_firmware.sh` builds them and the examples for ESP32,
  ESP32-S3 and ESP32-C3, and fails on a warning in a file of this
  repository. With `--core` it also fails unless the build used the version
  of the Arduino core that is named.
- `test/bench_device` measures the cycles of six multiplications for 18
  pairs of operands, and `test/bench_device/multiplications.py` reads the
  machine code to tell which instructions those are and whether the library
  uses any other. `test/build_firmware.sh` makes that report for every build
  of `test/bench_device`, and fails if the library has a multiplication that
  is not measured.
- `scripts/package.sh` builds the release ZIP, the same bytes every time,
  with its `SHA256SUMS`. `test/package/run.sh` installs that ZIP with
  arduino-cli into an empty sketchbook and the PlatformIO package into an
  empty project, and compiles the examples from the installed copies.
- `scripts/check_examples.sh`: no example includes a file from outside the
  package or an internal header, and every example that draws random
  numbers turns an entropy source on first.
- `scripts/check_version.sh`: the version is the same in both manifests,
  the sections of this file are in order, and every document names the
  release of mlkem-native that is vendored.
- `scripts/lint.sh`: the syntax of the shell scripts, ShellCheck, and the
  Python files.

### Tests on a board

- Run on an ESP32-S3 and on an ESP32-C3, with the cores 2.0.17, 3.3.12 and
  4.0.0, and on an ESP32-P4, with the cores 3.3.12 and 4.0.0, built with
  arduino-cli. `docs/device-test.md` is the procedure and `docs/measurements.md` the
  results: the time, the stack and the heap of each operation; the working
  memory, which is exactly what mlkem-native declares; the known-answer
  test of mlkem-native from the installed ZIP; and the key storage through
  resets in the middle of saves with each core.
- No reset left a stored key pair damaged or mixed with another. With the
  cores 3.3.12 and 4.0.0, 3 of 250 resets on the ESP32-C3 left no key pair
  at all, neither the previous one nor the new one: the NVS of ESP-IDF v5.5
  and v6.1 can erase the old value when it starts after a replacement that
  was cut short. It did not happen with core 2.0.17.
- On the ESP32-P4, 2 saves in 522 resets were refused and left no key pair
  either. A reset had stopped the erase of a flash page; NVS took the page
  for empty when it started again, and data written to it later did not
  read back right. Whether a reset stops an erase on the other two boards
  was not checked.
- An operation takes 3 to 11 ms on the ESP32-S3, 4 to 15 ms on the
  ESP32-C3 and 2 to 5 ms on the ESP32-P4, 6 to 21 KB of heap and up to
  4.6 KB of stack.
- Every multiplication instruction of the library is measured, and each
  took the same number of cycles for every pair of operands on the ESP32-S3
  and on the ESP32-C3, and on the ESP32-P4 with core 4.0.0. On the ESP32-P4
  with core 3.3.12, runs of 1000 calls differed by 1 to 4 cycles between
  pairs: less than one cycle of one multiplication would add, and not
  explained.
- On the ESP32-P4 the entropy source was off when the program started,
  although the ESP-IDF documentation for that chip says it is kept on: a
  program has to call `bootloader_random_enable()` there too.
- `test/serial_log.py` records what a board prints from its reset until a
  given line.

### Continuous integration and releases

- `.github/workflows/ci.yml`: the host tests with the 32-bit pass required,
  the firmware builds for each board with the cores 2.0.17, 3.3.12 and
  4.0.0, the package test with arduino-cli for the same three cores and
  with PlatformIO, the checks of the sources, and the release.
- Releases are made by CI. `scripts/release.sh` publishes version `X.Y.Z`
  when its section of this file gets a date: it creates the release as a
  draft, uploads the ZIP and `SHA256SUMS`, compares what was uploaded and
  then publishes, which is when GitHub creates the tag. Run again after a
  failure, it completes what is missing, from the tagged commit.
  `scripts/release_notes.sh` writes the notes: the section of this file,
  with the lines of each paragraph joined into one, the commits since the
  previous release and the revision of mlkem-native.
- `test/release/run.sh`, a step of the host tests: those scripts against
  repositories made on the spot and a stand-in for the GitHub CLI, with
  every call to GitHub made to fail in turn.

### Not tested, and limits

- No ESP32 has run the library. Its time, its stack and how its processor
  multiplies are not known.
- The builds for the ESP32-C3 and the ESP32-P4 have division instructions,
  which divide public values. How long they take was not measured. Nor was
  the time of the bit-manipulation instructions that core 4.0.0 uses on the
  ESP32-P4.
- CI builds nothing for the ESP32-P4.
- The key storage has been tested against resets, not against power cuts.
  The library does not work around the two losses of a record described
  above: a program must not let a stored key pair be the only copy while it
  is being replaced.
- The measurement of the multiplications is a measurement on one chip of
  each kind with two or three compilers, not a proof.
- The formal proofs of mlkem-native are run on 64-bit systems and do not
  transfer to a 32-bit one such as the ESP32. The code of the port is not
  formally verified.
- The library is not a FIPS-validated module, and it does not protect
  against power or electromagnetic analysis, or fault injection.
