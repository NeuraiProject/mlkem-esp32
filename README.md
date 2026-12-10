# mlkem-esp32

ML-KEM (FIPS 203, formerly Kyber) post-quantum key encapsulation for ESP32,
as an Arduino / PlatformIO library. It carries the three parameter sets,
ML-KEM-512, ML-KEM-768 and ML-KEM-1024, and is built on
[mlkem-native](https://github.com/pq-code-package/mlkem-native) v2.1.0,
vendored without modification.

## Status

**Under development. There is no release yet: do not use it yet.** What the
repository holds today:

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
  ESP32-C3 with the three generations of the Arduino core for the ESP32 that
  are in use: 2.0.17, 3.3 and 4.0.0;
- tests that run on a PC: mlkem-native's own tests of the core, the official
  NIST and Wycheproof test vectors, and tests of the API, of its failure
  paths, of its use from several threads and of the key storage, against a
  stand-in for NVS;
- the tests that need a board, which have run on an ESP32-S3 with each of
  those three cores, and a test of the package that the Arduino IDE and
  PlatformIO install. No ESP32 and no ESP32-C3 has run them: for those two
  chips the code has only been compiled;
- continuous integration, which runs all of the above on every push, and
  the scripts with which it publishes a release. They have been tested
  against a stand-in for GitHub, and have published nothing yet.

Still to come before version 0.1.0: the documentation of the API and of the
format of the keys stored in NVS. `CHANGELOG.md` follows the progress.

## Examples

| Sketch | What it shows |
| --- | --- |
| `mlkem_simple` | The three steps with ML-KEM-768: key pair, encapsulation, decapsulation. |
| `mlkem_demo_arduino` | The same in a task of its own, with the time and the memory each step takes, and what the library answers to a tampered ciphertext, an invalid public key, a damaged secret key and a wrong length. |
| `mlkem_encrypt_message` | A message encrypted for the holder of a key pair: the shared secret goes through HKDF-SHA256 and the message is encrypted with AES-256-GCM, both with the Mbed TLS of the core. |
| `mlkem_nvs_storage` | A key pair that is created on the first start and loaded from NVS on the following ones. |
| `mlkem_random_source` | Where the random numbers come from: the hardware generator with its entropy source, a source of the program's own registered with `mlkem::setRandomSource()`, and what the library does when the source fails. |
| `mlkem_test_vectors` | A self-test that runs on the board: mlkem-native's known-answer test for the three parameter sets, whose output must have the SHA-256 that mlkem-native publishes, and 51 of the NIST ACVP cases. |

A key is only as unpredictable as the random numbers it is made from. The
library does not turn the radio or any entropy source on: with Wi-Fi and
Bluetooth off, a sketch must call `bootloader_random_enable()` before it
generates a key pair or encapsulates, as every example does.

The examples need nothing but the core. Mbed TLS, which `mlkem_encrypt_message`
uses for HMAC and AES-GCM, is part of it, but each generation of the core
brings a different one: versions 2 and 3 offer `mbedtls/md.h` and
`mbedtls/gcm.h`, and version 4, in the core 4.0, only the PSA Crypto API.
`symmetric.cpp`, next to that sketch, holds both forms.

## Tests

```
test/host/run.sh
```

Needs Linux, a C compiler, a C++ compiler, binutils, Python 3, git and zip.
It checks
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
- runs the scripts that publish a release, against repositories made on the
  spot and a stand-in for the GitHub CLI (`test/release/run.sh`): what is
  published and when, the notes, the ZIP compared with the one of a clean
  checkout, and every call to GitHub made to fail in turn, to see that no
  failure leaves a tag without its complete release and that the next run
  completes it;
- runs, without a board, the scripts that judge the tests on a board:
  `reboots.py` against simulated boards that behave well and badly, and
  `multiplications.py` against disassembly written for the purpose;
- repeats the tests that depend on how the library is compiled with the
  working memory on the stack (`MLKEM_ESP32_USE_STACK`), with mlkem-native's
  option `MLK_CONFIG_SERIAL_FIPS202_ONLY`, and again as a 32-bit program,
  where pointers and `size_t` have the size they have on an ESP32.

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
scripts/check_version.sh
scripts/check_examples.sh
scripts/lint.sh
test/build_firmware.sh
test/package/run.sh
```

The first three only read the sources. The other two need PlatformIO, and
the last one also arduino-cli, each with its ESP32 platform; they compile,
and nothing is flashed.

- `scripts/check_version.sh` checks that the version is the same in
  `library.properties` and `library.json`, that the sections of
  `CHANGELOG.md` are in order, and that every document names the release of
  mlkem-native that is vendored.
- `scripts/check_examples.sh` reads the examples: none may include a file
  from outside the package or an internal header of the library, and each
  one that generates a key pair or encapsulates must turn an entropy source
  on in the first statement of `setup()`.
- `scripts/lint.sh` checks the scripts themselves: the syntax of the shell
  scripts, what [ShellCheck](https://www.shellcheck.net) finds in them, and
  that the Python files compile.
- `test/build_firmware.sh` builds, with PlatformIO and for ESP32, ESP32-S3
  and ESP32-C3, the six examples and the firmware of the tests that run on a
  board: `test/build_variants` (the three parameter sets in one program, in
  one task and in two at once), `test/bench_device` (time, stack and heap of
  each operation), `test/nvs_device` (the key storage on real flash, with
  `reboots.py`, which resets the board in the middle of a save) and
  `test/coexist_mldsa` (this library and
  [mldsa-esp32](https://github.com/NeuraiProject/mldsa-esp32) in one
  program). A warning in a file of this repository is a failure. For each
  build of `test/bench_device` it also reads the machine code, with
  `test/bench_device/multiplications.py`: every multiplication instruction
  in the code of the library must be in one of the functions whose time that
  firmware measures, and the library must not divide, except public values
  in two known places, nor call an arithmetic routine of the compiler's
  runtime. It builds with the `espressif32` platform that PlatformIO has
  installed, and `--core` names the Arduino core that the build must have
  used.
- `test/package/run.sh` builds the release ZIP with `scripts/package.sh`,
  twice, and the two must be the same file; installs it with arduino-cli
  into an empty sketchbook, as the Arduino IDE does with "Add .ZIP Library",
  and compiles the six examples from the installed copy for the three chips;
  and does the same with the package that PlatformIO builds, for two of the
  examples.

The firmware has been built with PlatformIO, and the examples of the
installed ZIP with arduino-cli, for three versions of the Arduino core for
the ESP32: 2.0.17, 3.3.12 and 4.0.0, which versions 6.13.0, 8.0.0 and 9.0.0
of PlatformIO's `espressif32` platform carry.

### On a board

`docs/device-test.md` is the procedure for the tests that need a board, and
`docs/measurements.md` what its last run found: the time, the stack and the
heap of each operation, how long the multiplications of the processor take,
and what the key storage does when the board is reset in the middle of a
save.

That run was on an ESP32-S3, with each of the three cores. On that chip, a
multiplication took the same number of cycles for every pair of operands
tried, which mlkem-native's defence against timing attacks assumes; that is
a measurement on one chip, not a proof, and it says nothing about the ESP32
or the ESP32-C3, which have not been measured. The key storage was tested
against resets, not against power cuts.

## Continuous integration and releases

`.github/workflows/ci.yml` runs on every push to `main` and on every pull
request: the host tests, with the 32-bit pass required; the firmware builds
and the package test, for each of the three cores above; and the three
checks of the sources. It runs the scripts above, and adds only what a
script cannot do for itself: installing the tools.

A release is made by CI, not by hand, and nobody pushes a tag:

1. `library.properties` and `library.json` carry the version, `X.Y.Z`, and
   while it is being worked on the first section of `CHANGELOG.md` is
   `## Unreleased`.
2. To release it, that title becomes `## X.Y.Z - YYYY-MM-DD` in a commit
   pushed to `main`.
3. When every test of that push has passed, `scripts/release.sh` builds the
   ZIP and `SHA256SUMS` from the commit, creates the release as a draft,
   uploads the two files, downloads them again and compares them, and only
   then publishes the draft, which is when GitHub creates the tag `vX.Y.Z`.
   The notes are that section of the changelog, the commits since the
   previous release and the revision of mlkem-native.
4. The next commit raises the version in both manifests and starts a new
   `## Unreleased` section.

The script looks at what exists and takes the release to its complete
state, so a run that fails half way is repaired by running the job again. A
push that changes nothing of this publishes nothing.

The ZIP of a release is the file that `scripts/package.sh` writes in a clean
checkout of its tag, byte for byte, so anybody can build it again and
compare it with `SHA256SUMS`.

## Upstream code

`UPSTREAM.md` records the exact mlkem-native revision, what is vendored, what
belongs to this port, and how to update.

## License

Apache-2.0; see `LICENSE`. The vendored mlkem-native code is licensed
Apache-2.0 OR ISC OR MIT; see `src/LICENSE.mlkem-native`.
