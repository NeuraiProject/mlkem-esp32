# Changelog

Changes to the mlkem library for ESP32, newest first.

## Unreleased

Work towards the first release, 0.1.0. Nothing has been published yet, and
the library cannot be used in a sketch yet.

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
