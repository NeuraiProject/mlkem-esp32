# Upstream code

The ML-KEM implementation in `src/` and the tests in `test/upstream/` are
vendored, unmodified, from
[mlkem-native](https://github.com/pq-code-package/mlkem-native).

| | |
| --- | --- |
| Release | `v2.1.0` |
| Commit | `4d69d6b0358e678e3a694ea1bb8404a41770f68e` |
| License | Apache-2.0 OR ISC OR MIT (`src/LICENSE.mlkem-native`) |
| Imported with | `scripts/update_mlkem_native.sh v2.1.0` |

## What is vendored

`UPSTREAM.sha256` lists every vendored file with its hash and its path
upstream:

- `mlkem/src/` → `src/`: the portable C implementation. The native backends
  (`mlkem/src/native`, `mlkem/src/fips202/native`) are left out, which is
  what mlkem-native's README prescribes for a C-only build.
- `mlkem/mlkem_native.h` → `src/mlkem_native.h`.
- `LICENSE` → `src/LICENSE.mlkem-native`.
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
| `src/mlkem_native_config.h` | Build configuration. Starts from upstream's file of the same name; every change is marked `ESP32 port:`. |
| `src/mlkem512_build.c`, `src/mlkem1024_build.c` | Compile the level-dependent sources again for ML-KEM-512 and ML-KEM-1024. |
| `src/mlkem_native_all.h` | Upstream's API for the three parameter sets in one header. Follows upstream's `examples/multilevel_build/mlkem_native_all.h`. |
| `src/mlkem_esp32.h`, `src/mlkem_esp32.c` | The C API of the port, the random source and secure wiping. |
| `src/esp32/mlkem_esp32_rng.c`, `src/esp32/mlkem_esp32_alloc.c` | The parts that need the ESP32 SDK: the hardware random generator and the heap. |
| `src/MLKEM.h`, `src/MLKEM512.h`, `src/MLKEM768.h`, `src/MLKEM1024.h` | The C++ classes. |
| `test/host/adapters/` | What upstream's tests need to run against this library on a PC. |
| `test/host/rng_host.c`, `test/host/alloc_host.c` | Stand-ins for `src/esp32/` in the tests of the port on a PC. |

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
  asks of validated modules, is off.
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
`mlkem_native.h`. Beyond that API it relies on four things. An update of
upstream that changes any of them shows up as a build error or as a failed
host test:

| What | Where it is used | What notices a change |
| --- | --- | --- |
| `mlk_zeroize()`, from the internal header `verify.h` | `src/mlkem_esp32.c`, to wipe outputs and for `mlkem_esp32_secure_zero()` | The build |
| `MLK_DEFAULT_ALIGN` and `MLK_ALIGN_UP()`, from `sys.h` | The counters of `src/esp32/mlkem_esp32_alloc.c` | The build |
| A block is freed with the size it was asked with | The same counters | `test/host/alloc_host.c` aborts |
| Key generation asks the random source for 64 bytes in one call, and encapsulation for 32 | The port has no encapsulation with fixed randomness: a test that must supply the randomness of a test vector registers a random source that returns it | The API contract test |

The position of the public key inside a secret key, which
`public_key_from_secret_key` uses, comes from FIPS 203 (Algorithm 16), not
from upstream's code.

## How upstream's tests are run

`test/host/run.sh` builds and runs the vendored tests without modifying
them. They include their files by paths relative to the mlkem-native
repository (`../../mlkem/src/poly.h`, `../notrandombytes/notrandombytes.h`),
so the script first makes a temporary tree with upstream's layout, out of
copies of files of this repository: every vendored file at the upstream path
that `UPSTREAM.sha256` records, plus the port's configuration, its two build
units, and `test/host/adapters/test_namespace.h`.

That last file stands in for upstream's `test/src/test_namespace.h`, which
forms the names of the API under test for a build of a single parameter set
and does not fit a multi-level build.

The known-answer test is `gen_KAT.c`: the SHA-256 of its output must be the
`kat-sha256` that `META.yml` gives for each parameter set.

## Updating

1. `scripts/update_mlkem_native.sh <tag-or-commit>`. Heed its warnings: they
   tell when upstream has changed which sources depend on the parameter set,
   in which case `src/mlkem512_build.c` and `src/mlkem1024_build.c` must
   follow, or when a vendored test includes a file that is not vendored.
2. Compare upstream's new `mlkem/mlkem_native_config.h` with
   `src/mlkem_native_config.h` and merge new options by hand, keeping the
   `ESP32 port:` changes.
3. `test/host/run.sh`.
4. Update the table at the top of this file, the version of mlkem-native
   named in `README.md`, `library.json` and `library.properties`, and
   `CHANGELOG.md`.
