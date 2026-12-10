# Changelog

Changes to the mlkem library for ESP32, newest first.

## Unreleased

Work towards the first release, 0.1.0. Nothing has been published yet. The
tests on a board have run on an ESP32-S3; no ESP32 and no ESP32-C3 has run
them.

### Added

- The cryptographic core: mlkem-native v2.1.0, vendored without modification.
  `UPSTREAM.md` records the exact revision, `scripts/update_mlkem_native.sh`
  imports it, and `scripts/check_upstream.sh` verifies that the vendored
  files are untouched.
- Build configuration for one library with ML-KEM-512, ML-KEM-768 and
  ML-KEM-1024 and a single copy of the code they share.
- Host tests, `test/host/run.sh`: mlkem-native's own known-answer,
  functional and unit tests, unmodified, for the three parameter sets.
  `test/host/clean_copy.sh` runs them from a clean copy of the repository,
  without network.
- The API. The classes `MLKEM512`, `MLKEM768` and `MLKEM1024` offer
  `generateKeypair`, `generateKeypairFromSeed`, `encapsulate`, `decapsulate`,
  `checkPublicKey`, `checkSecretKey`, `publicKeyFromSecretKey` and
  `secureZero`. They forward to a C API, `mlkem_esp32.h`, with one function
  per parameter set and operation, so that a program carries only the
  parameter sets it uses.
- Two rules on top of mlkem-native's: every input comes with its length,
  and a wrong length returns `MLKEM_ESP32_ERR_INVALID_LENGTH` before any
  memory or randomness is asked for; and when an operation fails, all its
  outputs are zero.
- Random source: `esp_fill_random()` by default, or one registered with
  `mlkem::setRandomSource()` (`mlkem_esp32_set_rng()` in C).
- Working memory from the internal heap, wiped before it is released.
  `-DMLKEM_ESP32_USE_STACK` keeps it on the stack of the calling task, and
  `-DMLKEM_ESP32_ALLOC_STATS` adds counters for measurements.
- `mlkem_native_all.h`: mlkem-native's own C API for the three parameter
  sets in one header.
- Host tests of the port: a round trip, a link check that the unused
  parameter sets are left out, and the rules of the API, each through the
  classes and through the C API.
- Official test vectors, run through the API on a PC: the 501 cases of NIST
  ACVP-Server v1.1.0.44 and the 1725 cases of Wycheproof. Every case is
  executed, none is omitted, and the calls to each function are counted. The
  192 Wycheproof cases with an input of the wrong length are rejected by the
  library itself, with `MLKEM_ESP32_ERR_INVALID_LENGTH`.
  `scripts/gen_acvp_vectors.py` and `scripts/gen_wycheproof_vectors.py`
  turn the vector files into C headers.
- `scripts/pinned.py`: the files the tests take from outside the repository
  (the vectors and kyber-py), each pinned to a revision and to a SHA-256 in
  `scripts/pinned.sha256`.
- More host tests of the port: every allocation and every request for
  randomness failing in turn, with the working memory of each operation
  checked against mlkem-native's `MLK_TOTAL_ALLOC_*` constants; registration
  and replacement of the random source; the machine code of a wipe done
  with `secureZero()`; interoperability in both directions with kyber-py, an
  independent implementation; two threads under ThreadSanitizer; and the
  symbols the library defines and leaves undefined.
- The tests that depend on how the library is compiled run three times:
  with the working memory on the heap, on the stack, and as a 32-bit
  program.
- Key storage in NVS. The classes `MLKEM512_NVS`, `MLKEM768_NVS` and
  `MLKEM1024_NVS` offer `generateAndSave`, `saveSeed`, `saveKeypair`,
  `loadKeypair`, `loadPublicKey`, `hasKeypair` and `eraseKeypair`, with an
  optional `mlkem::NvsError` that tells why a call failed. A namespace
  holds one record with a CRC-32: the 64-byte seed, or the secret key for a
  key pair that has no seed. The public key is not stored. `saveKeypair`
  stores a pair only after checking that the public key is the one the
  secret key carries and that the pair encapsulates and decapsulates. The
  free NVS entries are checked before writing. `src/MLKEM_NVS.h` describes
  the record.
- Host tests of the NVS classes, against stand-ins for the `Preferences`
  library and for the ESP32 heap: every save and erase cut off at each of
  its storage operations, damaged records, and failures of storage, memory
  and randomness.
- Six example sketches: `mlkem_simple`, `mlkem_demo_arduino`,
  `mlkem_encrypt_message` (HKDF-SHA256 and AES-256-GCM on the shared
  secret), `mlkem_nvs_storage`, `mlkem_random_source` (the entropy source of
  the hardware generator, a source of the program's own registered as the
  random source, and what the library does when the source fails) and
  `mlkem_test_vectors`. Every one turns the entropy source on with
  `bootloader_random_enable()` before anything else.
- The examples compile with the three generations of the Arduino core for
  the ESP32 that are in use, 2.0.17, 3.3 and 4.0.0. `mlkem_encrypt_message`
  takes HMAC and AES-GCM from the Mbed TLS of the core through
  `symmetric.cpp`, which uses `mbedtls/md.h` and `mbedtls/gcm.h` where they
  exist and the PSA Crypto API in the core 4.0, where Mbed TLS 4 offers
  nothing else.
- `mlkem_test_vectors`, a self-test that runs on the board through the
  public API. It follows the procedure of mlkem-native's known-answer test,
  `gen_KAT.c`, for the three parameter sets, and the SHA-256 of the text it
  produces must be the one mlkem-native publishes; and it runs 51 of the 501
  NIST ACVP cases, the first of each outcome in each of the 30 groups.
  `scripts/gen_kat_header.py` and `scripts/gen_acvp_vectors.py --subset`
  generate its two data headers.
- A host test of that self-test, built from the files of the sketch: its
  text is compared byte by byte with the output of `gen_KAT.c`, it is made
  to stop at every point where it can fail, and copies with one bit of
  their data changed must fail.
- Firmware for the tests on a board: `test/build_variants`, `test/bench_device`, `test/nvs_device` with
  `reboots.py`, which resets the board in the middle of a save and checks
  what loads afterwards, and `test/coexist_mldsa`, which uses this library
  and mldsa-esp32 in one program. `test/build_firmware.sh` builds them and
  the examples for ESP32, ESP32-S3 and ESP32-C3, and fails on a warning in a
  file of this repository. With `--core` it also fails unless the build
  used the version of the Arduino core that is named.
- `scripts/package.sh` builds the release ZIP for "Add .ZIP Library" of the
  Arduino IDE, the same bytes every time, with its `SHA256SUMS`.
  `test/package/run.sh` installs that ZIP with arduino-cli into an empty
  sketchbook and the PlatformIO package into an empty project, and compiles
  the examples from the installed copies.
- `scripts/check_examples.sh`: no example includes a file from outside the
  package or an internal header, and every example that draws random
  numbers turns an entropy source on first.
- `scripts/check_version.sh`: the version is the same in both manifests,
  the sections of this file are in order, and every document names the
  release of mlkem-native that is vendored.
- Releases made by CI. `scripts/release.sh` publishes version `X.Y.Z` when
  its section of this file gets a date: it creates the release as a draft,
  uploads the ZIP and `SHA256SUMS`, compares what was uploaded and then
  publishes, which is when GitHub creates the tag. Run again after a
  failure, it completes what is missing, from the tagged commit.
  `scripts/release_notes.sh` writes the notes: the section of this file,
  the commits since the previous release and the revision of mlkem-native.
- `test/release/run.sh`, a step of the host tests: those scripts against
  repositories made on the spot and a stand-in for the GitHub CLI, with
  every call to GitHub made to fail in turn.
- `.github/workflows/ci.yml`: the host tests with the 32-bit pass required,
  the firmware builds for each board with the cores 2.0.17, 3.3.12 and
  4.0.0, the package test with arduino-cli for the same three cores and
  with PlatformIO, the checks of the sources, and the release.
- `scripts/lint.sh`: the syntax of the shell scripts, ShellCheck, and the
  Python files.
- The tests on a board, run on an ESP32-S3 with the cores 2.0.17, 3.3.12
  and 4.0.0. `docs/device-test.md` is the procedure and
  `docs/measurements.md` the results: the time, the stack and the heap of
  each operation; the working memory, which is exactly what mlkem-native
  declares; the known-answer test of mlkem-native from the installed ZIP;
  and the key storage through 100 resets in the middle of saves with each
  core, which shows what resets do and not what power cuts do.
- `test/bench_device` measures the cycles of six multiplications for 18
  pairs of operands, and `test/bench_device/multiplications.py` reads the
  machine code to tell which instructions those are and whether the library
  uses any other. On the ESP32-S3 every multiplication instruction of the
  library is measured, and each took the same number of cycles for every
  pair of operands. `test/build_firmware.sh` makes that report for every
  build of `test/bench_device`, and fails if the library has a
  multiplication that is not measured.
- `test/serial_log.py` records what a board prints from its reset until a
  given line.
- The host tests also run the self-tests of `reboots.py` and
  `multiplications.py`, and repeat the tests that depend on how the library
  is compiled with mlkem-native's option `MLK_CONFIG_SERIAL_FIPS202_ONLY`,
  which `docs/measurements.md` gives figures for.

### Changed

- The examples and the test firmware that print from a task of their own
  create it on the processor core the sketch runs on. With the Arduino core
  2.0.17 and `Serial` on the USB port of the chip, a task on the other core
  lost part of what it printed.
- The PlatformIO package holds the same files as the ZIP. `library.json`
  now lists what is exported; before, it listed what was left out, and
  `.gitignore` and `UPSTREAM.sha256` got in.
