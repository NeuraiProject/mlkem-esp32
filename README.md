# mlkem-esp32

ML-KEM (FIPS 203, formerly Kyber) post-quantum key encapsulation for ESP32,
as an Arduino / PlatformIO library. It carries the three parameter sets,
ML-KEM-512, ML-KEM-768 and ML-KEM-1024, and is built on
[mlkem-native](https://github.com/pq-code-package/mlkem-native) v2.1.0,
vendored without modification.

## Status

**Under development. There is no release yet, and nothing has been tested on
a real board: do not use it yet.** What the repository holds today:

- the cryptographic core, mlkem-native v2.1.0, and the build configuration
  that puts the three parameter sets in one library;
- the API: the classes `MLKEM512`, `MLKEM768` and `MLKEM1024`
  (`src/MLKEM.h`), which forward to a C API (`src/mlkem_esp32.h`). On top of
  mlkem-native it checks the length of every input, and it leaves every
  output at zero when an operation fails;
- the random source, which is the ESP32 hardware generator unless the
  program registers its own, and the working memory, which comes from the
  internal heap;
- tests that run on a PC: mlkem-native's own tests of the core, and tests of
  the API.

Still to come before version 0.1.0: the official NIST and Wycheproof test
vectors, key storage in NVS, examples, and the tests on real boards.
`CHANGELOG.md` follows the progress.

## Tests

```
test/host/run.sh
```

Needs Linux, a C compiler and a C++ compiler; it does not use the network.
It checks that the vendored code is untouched and then, under
AddressSanitizer and UndefinedBehaviorSanitizer:

- builds and runs mlkem-native's known-answer, functional and unit tests for
  the three parameter sets. The known-answer output must have the SHA-256
  that mlkem-native publishes for each parameter set;
- runs a round trip through the classes and through the C API;
- checks that a program that uses one parameter set does not carry the code
  of the other two;
- checks the rules of the API through both interfaces: a wrong length is
  rejected before any work is done, every output is zero after every kind of
  failure, and a tampered ciphertext gives a different shared secret, not an
  error.

`test/host/clean_copy.sh` runs the same from a clean copy of the repository,
with no network access.

## Upstream code

`UPSTREAM.md` records the exact mlkem-native revision, what is vendored, what
belongs to this port, and how to update.

## License

Apache-2.0; see `LICENSE`. The vendored mlkem-native code is licensed
Apache-2.0 OR ISC OR MIT; see `src/LICENSE.mlkem-native`.
