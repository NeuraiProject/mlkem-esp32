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
