# mlkem-esp32

ML-KEM (FIPS 203, formerly Kyber) post-quantum key encapsulation for ESP32,
as an Arduino / PlatformIO library. It carries the three parameter sets,
ML-KEM-512, ML-KEM-768 and ML-KEM-1024, and is built on
[mlkem-native](https://github.com/pq-code-package/mlkem-native) v2.1.0,
vendored without modification.

## Status

**Under development. There is no release yet and the library cannot be used
in a sketch.** What the repository holds today:

- the cryptographic core, mlkem-native v2.1.0, and the build configuration
  that puts the three parameter sets in one library;
- mlkem-native's own tests of that core, which run on a PC.

Still to come before version 0.1.0: the random source and the memory
allocator for the ESP32, the C and C++ API, key storage in NVS, examples, and
the tests on real boards. `CHANGELOG.md` follows the progress.

## Tests

```
test/host/run.sh
```

Needs Linux and a C compiler; it does not use the network. It checks that
the vendored code is untouched, then builds and runs mlkem-native's
known-answer, functional and unit tests for the three parameter sets, under
AddressSanitizer and UndefinedBehaviorSanitizer. The known-answer output must
have the SHA-256 that mlkem-native publishes for each parameter set.

`test/host/clean_copy.sh` runs the same from a clean copy of the repository,
with no network access.

## Upstream code

`UPSTREAM.md` records the exact mlkem-native revision, what is vendored, what
belongs to this port, and how to update.

## License

Apache-2.0; see `LICENSE`. The vendored mlkem-native code is licensed
Apache-2.0 OR ISC OR MIT; see `src/LICENSE.mlkem-native`.
