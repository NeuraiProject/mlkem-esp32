# Upstream code

The ML-KEM implementation in `src/mlkem-native/` and the tests in `test/upstream/` are
vendored, unmodified, from
[mlkem-native](https://github.com/pq-code-package/mlkem-native).

| | |
| --- | --- |
| Release | `v2.1.0` |
| Commit | `4d69d6b0358e678e3a694ea1bb8404a41770f68e` |
| License | Apache-2.0 OR ISC OR MIT (`src/mlkem-native/LICENSE.mlkem-native`) |
| Imported with | `scripts/update_mlkem_native.sh v2.1.0` |

## What is vendored

[`UPSTREAM.sha256`](UPSTREAM.sha256) lists every vendored file with its hash and its path
upstream:

- `mlkem/src/` → `src/mlkem-native/`: the portable C implementation. The native backends
  (`mlkem/src/native`, `mlkem/src/fips202/native`) are left out, which is
  what mlkem-native's README prescribes for a C-only build.
- `mlkem/mlkem_native.h` → `src/mlkem-native/mlkem_native.h`.
- `LICENSE` → `src/mlkem-native/LICENSE.mlkem-native`.
- mlkem-native's own tests of the core → `test/upstream/`, each at the path
  it has upstream, because they include one another by relative path:
  `test/src/gen_KAT.c`, `test/src/test_mlkem.c`, `test/src/test_unit.c`,
  `test/src/test_common.h`, `test/notrandombytes/`,
  `test/test_vectors/expected_test_vectors.h` and `META.yml`, which holds the
  hashes of the known-answer tests.

`scripts/check_upstream.sh` fails if any of those files differs from its
recorded hash, if `src/` holds a file that is neither vendored nor one of the
port's, or if `test/upstream/` holds a file that is not vendored. With
`--online` it also compares against GitHub.

## What belongs to the port

| File | Purpose |
| --- | --- |
| `src/mlkem_native.h` | Forwards the original public include path to `src/mlkem-native/mlkem_native.h` for each parameter set. |
| `src/mlkem_native_config.h` | Build configuration. Starts from upstream's file of the same name; every change is marked `ESP32 port:`. |
| `src/mlkem512_build.c`, `src/mlkem1024_build.c` | Compile the level-dependent sources again for ML-KEM-512 and ML-KEM-1024. |
| `src/mlkem_native_all.h` | Upstream's API for the three parameter sets in one header. Follows upstream's `examples/multilevel_build/mlkem_native_all.h`. |
| `src/mlkem_esp32.h`, `src/mlkem_esp32.c` | The C API of the port, the random source and secure wiping. |
| `src/esp32/mlkem_esp32_rng.c`, `src/esp32/mlkem_esp32_alloc.c` | The parts that need the ESP32 SDK: the hardware random generator and the heap. |
| `src/MLKEM.h`, `src/MLKEM512.h`, `src/MLKEM768.h`, `src/MLKEM1024.h` | The C++ classes. |
| `src/MLKEM_NVS.h`, `src/MLKEM512_NVS.h`, `src/MLKEM768_NVS.h`, `src/MLKEM1024_NVS.h` | Key storage in NVS, on top of the C++ classes. What is stored and how it is checked follows upstream: see below. |
| `test/host/adapters/` | What upstream's tests need to run against this library on a PC. |
| `test/host/rng_host.c`, `test/host/alloc_host.c` | Stand-ins for `src/esp32/` in the tests of the port on a PC. |
| `test/host/vectors.cpp`, `scripts/gen_acvp_vectors.py`, `scripts/gen_wycheproof_vectors.py` | The official test vectors through the API of the port. They follow upstream's `test/acvp/` and `test/wycheproof/`, which are not vendored: see below. |
| `test/host/alloc_fault.cpp`, `test/host/rng_fault.cpp` | Allocation and randomness failures through the API of the port, after upstream's `test/src/test_alloc.c` and `test/src/test_rng_fail.c`, which are not vendored either. |
| `test/host/mock/`, `test/host/nvs_test.cpp` | Stand-ins for the ESP-IDF NVS API and for the ESP32 heap, and the tests of the NVS classes on a PC. |
| `examples/mlkem_test_vectors/kat.cpp`, `scripts/gen_kat_header.py`, `test/host/example_kat.cpp` | Upstream's known-answer test for a sketch, through the API of the port. The procedure is the one of upstream's `test/src/gen_KAT.c`: see below. |
| `examples/mlkem_test_vectors/acvp.cpp`, `scripts/gen_acvp_vectors.py --subset` | 51 of the NIST ACVP cases for the same sketch, run and judged as `test/host/vectors.cpp` does. |

### Changes to the configuration

Compared with upstream's `mlkem/mlkem_native_config.h`:

- `MLK_CONFIG_MULTILEVEL_BUILD`, and `MLK_CONFIG_MULTILEVEL_WITH_SHARED`
  unless a build unit asks for `MLK_CONFIG_MULTILEVEL_NO_SHARED`: one library
  with ML-KEM-512, 768 and 1024 and a single copy of the shared code. This is
  the multi-level build of upstream's `examples/multilevel_build`. Each
  source file compiled on its own gives ML-KEM-768, upstream's default
  parameter set, plus the shared code.
- `MLK_CONFIG_CUSTOM_RANDOMBYTES`: randomness comes from
  `mlkem_esp32_randombytes()` instead of the generic symbol `randombytes()`.
- `MLK_CONFIG_CUSTOM_ALLOC_FREE`, unless built with
  `-DMLKEM_ESP32_USE_STACK`: the working memory of each operation comes from
  `mlkem_esp32_alloc()` instead of the stack, which is upstream's default.

Everything else is as upstream ships it. In particular:

- The namespace prefix is upstream's, `PQCP_MLKEM_NATIVE_MLKEM`. The
  parameter set is appended to it for level-dependent symbols
  (`PQCP_MLKEM_NATIVE_MLKEM768_keypair`).
- `MLK_CONFIG_SERIAL_FIPS202_ONLY` is off. Upstream provides it for FIPS 202
  implementations that support a single active Keccak computation, such as
  some hardware accelerators, and says to enable it only when necessary.
- `MLK_CONFIG_KEYGEN_PCT`, the pairwise consistency test that FIPS 140-3
  asks of validated modules, is off. The NVS classes make the same test, on
  a key pair that comes from outside, before they store it: see "Key storage
  in NVS" below.
- The default `mlk_zeroize()` and the default value barrier are used. With
  GCC, which is what the ESP32 toolchains are, both rely on an empty inline
  assembly statement.

### Functions the core expects from the port

The configuration declares three functions that the core calls and does not
define:

| Function | Contract |
| --- | --- |
| `int mlkem_esp32_randombytes(uint8_t *out, size_t outlen)` | Fills `out` with `outlen` random bytes. Returns zero on success and non-zero on failure, in which case the operation returns `MLK_ERR_RNG_FAIL`. |
| `void *mlkem_esp32_alloc(size_t alignment, size_t size)` | Returns `size` bytes aligned to `alignment`, which is `MLK_DEFAULT_ALIGN`, or `NULL`, in which case the operation returns `MLK_ERR_OUT_OF_MEMORY`. |
| `void mlkem_esp32_free(void *ptr, size_t size)` | Releases a block that `mlkem_esp32_alloc()` returned; `size` is the size it was asked for. The core has already wiped the block. |

`mlkem_esp32_randombytes()` is in `src/mlkem_esp32.c`: it calls the random
source the program registered, or the default one, which is in
`src/esp32/mlkem_esp32_rng.c`. The allocator is in
`src/esp32/mlkem_esp32_alloc.c`. For upstream's tests on a PC,
`test/host/adapters/` provides the three functions, so that those tests run
against the core without any code of the port.

### What the port relies on

The port reaches the cryptography only through upstream's public API,
`mlkem_native.h`. Beyond that API it relies on five things. An update of
upstream that changes any of them shows up as a build error or as a failed
host test:

| What | Where it is used | What notices a change |
| --- | --- | --- |
| `mlk_zeroize()`, from the internal header `verify.h` | `src/mlkem_esp32.c`, to wipe outputs and for `mlkem_esp32_secure_zero()` | The build |
| `MLK_DEFAULT_ALIGN` and `MLK_ALIGN_UP()`, from `sys.h` | The counters of `src/esp32/mlkem_esp32_alloc.c` | The build |
| A block is freed with the size it was asked with | The same counters | `test/host/alloc_host.c` aborts |
| Key generation asks the random source for 64 bytes in one call, and encapsulation for 32 | The port has no encapsulation with fixed randomness: a test that must supply the randomness of a test vector registers a random source that returns it. The self-test sketch does the same on the board | The API contract test; `test/host/vectors.cpp` and `examples/mlkem_test_vectors/test_random.cpp`, whose random sources fail any other request |
| `MLK_TOTAL_ALLOC_<level>_{KEYPAIR,ENCAPS,DECAPS}`, from `mlkem_native.h`, are the most bytes each operation has on request at once | The figures the documentation gives for the heap an operation needs | `test/host/alloc_fault.cpp` requires the equality, as upstream's `test_alloc.c` does |

The position of the public key inside a secret key, which
`public_key_from_secret_key` uses, comes from FIPS 203 (Algorithm 16), not
from upstream's code.

### Key storage in NVS

The NVS classes (`src/MLKEM_NVS.h`) belong to the port and use the library
only through its C++ classes. The record, the CRC and the handling of NVS
are the port's own. What is stored, and what is checked, is taken from
upstream:

| In the NVS classes | From upstream |
| --- | --- |
| A key pair made here is stored as its 64-byte seed, and `generateAndSave()` asks the random source for those 64 bytes in one request | `mlk_kem_keypair` in `kem.c`: one request of 64 bytes, handed to `keypair_derand` as its `coins`, `d` followed by `z`. It is the seed format of the NIST and Wycheproof vectors. |
| A secret key that is loaded passes the hash check before it is given out | `mlk_kem_check_sk`, which is the check `dec` makes (FIPS 203, section 7.3). |
| That check does not cover `z`, the last 32 bytes of a secret key, so `z` is protected in storage by the CRC of the record alone, and the tests compare whole secret keys byte by byte | `mlk_kem_check_sk` compares the hash of the public key and nothing else. |
| `saveKeypair()` stores a pair only if a secret encapsulated with the public key is recovered with the secret key | `mlk_check_pct` in `kem.c`, upstream's pairwise consistency test (FIPS 203, section 7.1): `enc`, then `dec`, then a comparison of the two secrets. |

## How upstream's tests are run

`test/host/run.sh` builds and runs the vendored tests without modifying
them. They include their files by paths relative to the mlkem-native
repository (`../../mlkem/src/poly.h`, `../notrandombytes/notrandombytes.h`),
so the script first makes a temporary tree with upstream's layout, out of
copies of files of this repository: every vendored file at the upstream path
that `UPSTREAM.sha256` records, plus the port's configuration, its two build
units, and `test/host/adapters/test_namespace.h`. In that temporary tree,
`mlkem/mlkem-native` points to `mlkem/src` so both sets of include paths
resolve to the same files.

That last file stands in for upstream's `test/src/test_namespace.h`, which
forms the names of the API under test for a build of a single parameter set
and does not fit a multi-level build.

The known-answer test is `gen_KAT.c`: the SHA-256 of its output must be the
`kat-sha256` that `META.yml` gives for each parameter set.

### The known-answer test in the example sketch

`examples/mlkem_test_vectors` runs the same test on a board. It cannot use
`gen_KAT.c` itself: that file includes its headers by paths of the
mlkem-native repository, prints with `printf`, keeps keys and ciphertext in
local variables (6304 bytes for ML-KEM-1024), and derives its randomness
with the SHAKE-256 of the core, which is internal. And `test/upstream/` is
not part of the package a user installs.

The sketch has a routine of its own instead, `kat.cpp`, that uses only the
classes of the port, so that it tests what a sketch calls. What it takes
from `gen_KAT.c`:

| From `gen_KAT.c` | In the sketch |
| --- | --- |
| The seed, and the number of iterations, `NTESTS_KAT` | `scripts/gen_kat_header.py` reads both from the vendored file; neither is typed in anywhere. |
| `coins = SHAKE-256(seed)`, and in each iteration `coins = SHAKE-256(coins)`, 96 bytes: 64 for the key generation and 32 for the encapsulation | The same script computes the 100 values, which are the same for the three parameter sets, into `kat_data.h`. It stops if the lines of `gen_KAT.c` that derive and use `coins` are not the ones it knows. |
| `keypair_derand(coins)`, `enc_derand(coins + 64)`, `dec` | `generateKeypairFromSeed()` with the first 64 bytes; `encapsulate()` with a random source, registered for the length of the test, that returns the other 32; `decapsulate()`. |
| The output: `pk`, `sk`, `ct` and `ss` of each iteration as `name = <hexadecimal>` and a line feed | The same text, byte for byte, handed in pieces to a function that hashes it. |
| The SHA-256 of that text must be the `kat-sha256` of `META.yml` | The three hashes are copied from the vendored `META.yml` into `kat_data.h`. |

`test/host/run.sh` builds that routine from the files of the sketch and
compares its text with the output of `gen_KAT.c`, byte by byte, for the three
parameter sets. It also checks that `kat_data.h` is what the script writes
today.

## How the official test vectors are run

Upstream runs the NIST ACVP and the Wycheproof vectors with a Python client
and a C program for each (`test/acvp/`, `test/wycheproof/`). They call
upstream's API directly, one process per case, and are not vendored. This
library runs the same vectors through its own API instead
(`test/host/vectors.cpp`), and takes from upstream's programs which call
each kind of case makes and what counts as a pass:

| Upstream | Taken from it |
| --- | --- |
| `test/acvp/acvp_client.py`, `test/acvp/acvp_mlkem.c` | A key generation seed is `d` followed by `z`. Encapsulation cases give the randomness `m`. Decapsulation cases with `keyFormat` `seed` generate the key pair first. Key check cases compare `testPassed` with the result of the check. |
| `test/wycheproof/wycheproof_client.py`, `test/wycheproof/wycheproof_mlkem.c` | The four kinds of file, and that a case marked invalid must make the call fail. |
| `test/src/test_alloc.c` | Which operations count towards each `MLK_TOTAL_ALLOC_*` constant: the two key checks count with key generation. |
| `test/src/test_rng_fail.c` | Count the requests for randomness of each operation, then fail each in turn. |

One difference is deliberate. Upstream's programs turn down an input of the
wrong length themselves, because upstream's API takes no lengths. Here every
input goes to the library with the length it has in the vector, and the
library must return `MLKEM_ESP32_ERR_INVALID_LENGTH`.

The vector files come from the revisions pinned in `scripts/pinned.py`,
which this library chooses on its own. They are not the ones upstream v2.1.0
tests against by default:

| Source | Pinned here | Upstream v2.1.0 |
| --- | --- | --- |
| NIST ACVP-Server | v1.1.0.44, commit `c719d09ba78c58c8a2083f0967c23fafb2e088bc` | v1.1.0.43, commit `975de31eb83d87039ec88934fdc47d8c312b892d` |
| Wycheproof | commit `c0cfeee0654850a5f407628a00381e6e685227cd` | commit `3fa63dd0344abb611f1fb1d77e119938603ea230` |

The NIST revision pinned here has 66 decapsulation cases more than
upstream's, 501 in all. The twelve ML-KEM files of Wycheproof are the same,
byte for byte, at both commits.

## Updating

1. `scripts/update_mlkem_native.sh <tag-or-commit>`. Heed its warnings: they
   tell when upstream has changed which sources depend on the parameter set,
   in which case `src/mlkem512_build.c` and `src/mlkem1024_build.c` must
   follow, or when a vendored test includes a file that is not vendored.
2. Compare upstream's new `mlkem/mlkem_native_config.h` with
   `src/mlkem_native_config.h` and merge new options by hand, keeping the
   `ESP32 port:` changes.
3. Compare upstream's `test/acvp/`, `test/wycheproof/`, `test/src/test_alloc.c`
   and `test/src/test_rng_fail.c` with the previous release. A change in how
   a kind of case is run, or in which operations count towards each
   `MLK_TOTAL_ALLOC_*` constant, must be followed in `test/host/vectors.cpp`,
   the two generators, `test/host/alloc_fault.cpp` and
   `test/host/rng_fault.cpp`.
4. `scripts/gen_kat_header.py`, which writes `kat_data.h` again from the new
   `gen_KAT.c` and `META.yml`. If it stops because the procedure of
   `gen_KAT.c` has changed, `examples/mlkem_test_vectors/kat.cpp` and the
   script must follow it first.
5. `test/host/run.sh`.
6. Update the table at the top of this file, the version of mlkem-native
   named in `README.md`, `library.json` and `library.properties`, and
   `CHANGELOG.md`.

The revisions of the test vectors and of kyber-py are updated apart from
upstream: change them in `scripts/pinned.py`, run `scripts/pinned.py
--record`, review what changed in `scripts/pinned.sha256`, and bring the
expected numbers of cases and calls in the two generators and in
`test/host/vectors.cpp` up to date, then write the header of the sketch
again with `scripts/gen_acvp_vectors.py --subset --out
examples/mlkem_test_vectors/acvp_vectors.h` and bring the numbers in
`test/host/example_kat.cpp` up to date. The tests fail until they agree.
