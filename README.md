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
- key storage in NVS: the classes `MLKEM512_NVS`, `MLKEM768_NVS` and
  `MLKEM1024_NVS` (`src/MLKEM_NVS.h`) keep one key pair per NVS namespace,
  as a single record with a CRC, so that a save that is interrupted leaves
  the previous key pair or the new one. NVS is not encrypted unless NVS
  encryption is enabled, and erasing a key does not overwrite the flash
  that held it;
- six example sketches, listed below. They compile for ESP32, ESP32-S3 and
  ESP32-C3 with version 3.3 of the Arduino core, the only one tried so far;
- tests that run on a PC: mlkem-native's own tests of the core, the official
  NIST and Wycheproof test vectors, and tests of the API, of its failure
  paths, of its use from several threads and of the key storage, against a
  stand-in for NVS;
- the firmware of the tests that need a board, which so far has only been
  compiled, and a test of the package that the Arduino IDE and PlatformIO
  install.

Still to come before version 0.1.0: the tests on real boards. `CHANGELOG.md`
follows the progress.

## Examples

| Sketch | What it shows |
| --- | --- |
| `mlkem_simple` | The three steps with ML-KEM-768: key pair, encapsulation, decapsulation. |
| `mlkem_demo_arduino` | The same in a task of its own, with the time and the memory each step takes, and what the library answers to a tampered ciphertext, an invalid public key, a damaged secret key and a wrong length. |
| `mlkem_encrypt_message` | A message encrypted for the holder of a key pair: the shared secret goes through HKDF-SHA256 and the message is encrypted with AES-256-GCM. |
| `mlkem_nvs_storage` | A key pair that is created on the first start and loaded from NVS on the following ones. |
| `mlkem_random_source` | Where the random numbers come from: the hardware generator with its entropy source, and a generator of the program's own (CTR-DRBG) registered with `mlkem::setRandomSource()`. |
| `mlkem_test_vectors` | A self-test that runs on the board: mlkem-native's known-answer test for the three parameter sets, whose output must have the SHA-256 that mlkem-native publishes, and 51 of the NIST ACVP cases. |

A key is only as unpredictable as the random numbers it is made from. The
library does not turn the radio or any entropy source on: with Wi-Fi and
Bluetooth off, a sketch must call `bootloader_random_enable()` before it
generates a key pair or encapsulates, as every example does.

## Tests

```
test/host/run.sh
```

Needs Linux, a C compiler, a C++ compiler, binutils and Python 3. It checks
that the vendored code is untouched and that the sanitizers of the toolchain
do stop a faulty program, and then, under AddressSanitizer and
UndefinedBehaviorSanitizer:

- builds and runs mlkem-native's known-answer, functional and unit tests for
  the three parameter sets. The known-answer output must have the SHA-256
  that mlkem-native publishes for each parameter set;
- runs a round trip through the classes and through the C API;
- checks that a program that uses one parameter set does not carry the code
  of the other two, through the classes, the C API and the NVS classes;
- checks the rules of the API through both interfaces: a wrong length is
  rejected before any work is done, every output is zero after every kind of
  failure, and a tampered ciphertext gives a different shared secret, not an
  error;
- runs the official test vectors through the API: the 501 cases of NIST
  ACVP-Server v1.1.0.44 and the 1725 cases of Wycheproof, 192 of which carry
  an input of the wrong length. Every case read must be executed and none
  omitted, and the calls made to each function are counted against the
  numbers expected for those revisions;
- makes every allocation and every request for randomness fail in turn, and
  checks that the working memory each operation asks for is exactly what
  mlkem-native publishes in its `MLK_TOTAL_ALLOC_*` constants;
- checks the registration of a random source, and reads the machine code to
  see that a wipe done with `secureZero()` is not optimized away;
- tests the NVS classes against a stand-in for the `Preferences` library
  of the Arduino core: every save and every erase is cut off at each of its
  storage operations, and what loads afterwards must be the previous key
  pair or the new one, compared byte by byte; records with a flipped bit, a
  wrong length or a wrong field, and mixes of two records, must not load;
  and storage, memory and randomness are made to fail. A write to this
  stand-in either happens or does not: what a real ESP32 does when it is
  reset in the middle of a write is for the tests on the board;
- builds the self-test of the `mlkem_test_vectors` sketch from the files of
  the sketch and runs it: the text of its known-answer test must be the
  output of mlkem-native's `gen_KAT.c`, byte by byte, for the three parameter
  sets; its NIST ACVP cases must pass; the random source of the program must
  be back in place when it ends, also when it ends half way; and copies of
  the sketch with one bit of their data changed must fail;
- exchanges keys, ciphertexts and shared secrets in both directions with
  [kyber-py](https://github.com/GiacomoPope/kyber-py), an independent
  implementation of ML-KEM;
- runs two threads at once under ThreadSanitizer;
- checks the symbols of the library: the code shared by the three parameter
  sets exists once, every global symbol has the library's prefix, and the
  generic `randombytes()` is neither defined nor called;
- repeats the tests that depend on how the library is compiled with the
  working memory on the stack (`MLKEM_ESP32_USE_STACK`), and again as a
  32-bit program, where pointers and `size_t` have the size they have on an
  ESP32.

The test vectors and kyber-py are not in the repository. `scripts/pinned.py`
downloads them the first time into `test/.cache`, each from a pinned
revision, and checks every file against the SHA-256 recorded in
`scripts/pinned.sha256` on every run. A file that is missing or does not
match is a failure, not a skipped test. After that first time the tests do
not use the network. To show it, the vectors are run a second time with
downloads forbidden and, where the system allows it, in a network namespace
that has no interfaces.

The 32-bit pass needs the 32-bit libraries of the compiler, sanitizers
included (`gcc-multilib` and `g++-multilib` on Debian and Ubuntu). Without
them it is announced as not executed and the rest still counts; with
`MLKEM_REQUIRE_32BIT=1` it is a failure.

`test/host/clean_copy.sh` runs the same from a clean copy of the repository,
with no network access once the pinned files are in place.

### Firmware and package

```
scripts/check_examples.sh
test/build_firmware.sh
test/package/run.sh
```

The first only reads the sources. The other two need PlatformIO, and the
last one also arduino-cli, each with its ESP32 platform; they compile, and
nothing is flashed.

- `scripts/check_examples.sh` reads the examples: none may include a file
  from outside the package or an internal header of the library, and each
  one that generates a key pair or encapsulates must turn an entropy source
  on in the first statement of `setup()`.
- `test/build_firmware.sh` builds, with PlatformIO and for ESP32, ESP32-S3
  and ESP32-C3, the six examples and the firmware of the tests that run on a
  board: `test/build_variants` (the three parameter sets in one program, in
  one task and in two at once), `test/bench_device` (time, stack and heap of
  each operation), `test/nvs_device` (the key storage on real flash, with
  `reboots.py`, which resets the board in the middle of a save) and
  `test/coexist_mldsa` (this library and
  [mldsa-esp32](https://github.com/NeuraiProject/mldsa-esp32) in one
  program). A warning in a file of this repository is a failure.
- `test/package/run.sh` builds the release ZIP with `scripts/package.sh`,
  twice, and the two must be the same file; installs it with arduino-cli
  into an empty sketchbook, as the Arduino IDE does with "Add .ZIP Library",
  and compiles the six examples from the installed copy for the three chips;
  and does the same with the package that PlatformIO builds, for two of the
  examples.

## Upstream code

`UPSTREAM.md` records the exact mlkem-native revision, what is vendored, what
belongs to this port, and how to update.

## License

Apache-2.0; see `LICENSE`. The vendored mlkem-native code is licensed
Apache-2.0 OR ISC OR MIT; see `src/LICENSE.mlkem-native`.
