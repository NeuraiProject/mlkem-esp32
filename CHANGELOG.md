# Changelog

Changes to the mlkem library for ESP32, newest first.

## Unreleased

Work towards the first release, 0.1.0. Nothing has been published yet, and
nothing has been tested on a real board yet.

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
