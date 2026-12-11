# mlkem-esp32

ML-KEM (FIPS 203, formerly Kyber) post-quantum key encapsulation for ESP32,
as an Arduino / PlatformIO library. It carries the three parameter sets,
ML-KEM-512, ML-KEM-768 and ML-KEM-1024, and is built on
[mlkem-native](https://github.com/pq-code-package/mlkem-native) v2.1.0,
vendored without modification.

## Features

- **FIPS 203, the three parameter sets** in one library: `MLKEM512`,
  `MLKEM768` and `MLKEM1024`. A program carries only the ones it uses. This
  library is not a FIPS-validated module.
- **Checked inputs, clean failures.** Every input comes with its length,
  which is checked before anything else, and when a call fails all of its
  outputs are zero.
- **Hardware random numbers, or your own.** The ESP32 hardware generator by
  default, and a random source of yours if you register one; see
  [Random numbers](#random-numbers) for when the hardware one is truly
  random.
- **Small.** 6 to 21 KB of heap and up to 4.6 KB of stack for the length
  of a call, which takes 3 to 11 ms on an ESP32-S3, 4 to 15 ms on an
  ESP32-C3 and 2 to 5 ms on an ESP32-P4.
- **Key storage in NVS.** A key pair kept in flash across restarts, as one
  78-byte record with a checksum: loading gives a whole key pair or an
  error, never a mix of two.
- **Tested against the official vectors.** mlkem-native's own tests, every
  NIST ACVP case and every Wycheproof case run on a PC; mlkem-native's
  known-answer test runs on the board, in an example sketch.
- **Three generations of the Arduino core for the ESP32**: 2.0.17, 3.3 and
  4.0.0.

**What has run on hardware.** An ESP32-S3 and an ESP32-C3, with each of
those three cores, and an ESP32-P4, with the cores 3.3 and 4.0.0, the two
that support it: every figure in this document comes from those three
boards. For the ESP32 the library and its examples are compiled, and nothing
has run on that chip.

## About ML-KEM

ML-KEM (Module-Lattice-Based Key-Encapsulation Mechanism) is the
post-quantum scheme for agreeing on a key that NIST standardized as
[FIPS 203](https://csrc.nist.gov/pubs/fips/203/final) in August 2024. It is
derived from CRYSTALS-Kyber. Its security rests on the Module Learning With
Errors problem, which is believed to be hard for quantum computers too,
unlike the problems behind RSA and elliptic curves.

A key-encapsulation mechanism lets two sides agree on a secret over a
channel that others can read:

1. The receiver generates a key pair and gives out the public key.
2. The sender *encapsulates* to that public key. It gets a 32-byte shared
   secret, which it keeps, and a ciphertext, which it sends.
3. The receiver *decapsulates* the ciphertext with the secret key and gets
   the same shared secret.

Both sides then derive the keys of a symmetric cipher from the shared
secret. The [mlkem_encrypt_message](examples/mlkem_encrypt_message/) example
does it with HKDF-SHA256 and AES-256-GCM.

Two things ML-KEM does not do:

- **It does not encrypt a message.** It gives the two sides a secret; the
  message is encrypted with a symmetric cipher keyed from it.
- **It does not say who the other side is.** A public key that arrives over
  a channel an attacker controls can be the attacker's. It has to be
  authenticated by other means, for example with a signature:
  [mldsa-esp32](https://github.com/NeuraiProject/mldsa-esp32) is the
  companion library for ML-DSA signatures, and the two work in one program.

FIPS 203 calls the public key "encapsulation key" and the secret key
"decapsulation key". This library uses the names of mlkem-native.

## Parameter sets and sizes

| | ML-KEM-512 | ML-KEM-768 | ML-KEM-1024 |
| --- | --- | --- | --- |
| Security category of FIPS 203 | 1 | 3 | 5 |
| At least as hard to break as | AES-128 | AES-192 | AES-256 |
| Public key | 800 B | 1,184 B | 1,568 B |
| Secret key | 1,632 B | 2,400 B | 3,168 B |
| Ciphertext | 768 B | 1,088 B | 1,568 B |
| Shared secret | 32 B | 32 B | 32 B |
| Seed | 64 B | 64 B | 64 B |

NIST recommends ML-KEM-768 as the default parameter set (FIPS 203, section
8), and it is the one the examples use. The three have the same API; only
the sizes, the memory and the time change.

## Requirements

- A board with an ESP32, an ESP32-S3 or an ESP32-C3, and the Arduino core
  for the ESP32: 2.0.17, 3.3 or 4.0.0. Or a board with an ESP32-P4, and the
  core 3.3 or 4.0.0.
- The Arduino IDE, arduino-cli or PlatformIO.
- For the length of a call, 6 to 21 KB of free internal heap and 4.6 KB of
  free stack, depending on the operation and the parameter set; see
  [Memory and time](#memory-and-time).
- Room for the keys and the ciphertext: 3.2 KB for ML-KEM-512, 4.7 KB for
  ML-KEM-768 and 6.3 KB for ML-KEM-1024.

## Installation

The library is not in the Arduino Library Manager nor in the PlatformIO
registry. It installs from the ZIP of a
[release](https://github.com/NeuraiProject/mlkem-esp32/releases) or from
the repository.

### Arduino IDE

1. Download `mlkem-esp32-0.2.0.zip` from the
   [releases](https://github.com/NeuraiProject/mlkem-esp32/releases).
2. Sketch > Include Library > Add .ZIP Library, and choose the file.

The library is called `mlkem`, and its examples come with it.

### arduino-cli

```sh
arduino-cli config set library.enable_unsafe_install true
arduino-cli lib install --zip-path mlkem-esp32-0.2.0.zip
```

or, from the repository,
`arduino-cli lib install --git-url https://github.com/NeuraiProject/mlkem-esp32.git`.

### PlatformIO

Add to `platformio.ini`:

```ini
lib_deps =
    https://github.com/NeuraiProject/mlkem-esp32.git#v0.2.0
```

`#v0.2.0` selects this release. Omit the tag to use the newest commit
in the repository. PlatformIO can also install the release ZIP.

## Quick start

The three parameter sets have the same API. Include the header of the one
you want and use the class of the same name:

```cpp
#include <Arduino.h>
#include <bootloader_random.h>

#include <MLKEM768.h>  // or <MLKEM512.h> or <MLKEM1024.h>

// Keys and ciphertext take 4.7 KB together: keep them off the stack.
static uint8_t pk[MLKEM768::PUBLIC_KEY_SIZE];
static uint8_t sk[MLKEM768::SECRET_KEY_SIZE];
static uint8_t ct[MLKEM768::CIPHERTEXT_SIZE];
static uint8_t senderSecret[MLKEM768::SHARED_SECRET_SIZE];
static uint8_t receiverSecret[MLKEM768::SHARED_SECRET_SIZE];

void setup() {
  // With Wi-Fi and Bluetooth off, the hardware random generator needs
  // this entropy source: see "Random numbers".
  bootloader_random_enable();
  Serial.begin(115200);
  delay(1000);

  // Receiver: generate a key pair, and give out the public key
  int ret = MLKEM768::generateKeypair(pk, sk);

  // Sender: make a shared secret, and the ciphertext that carries it
  if (ret == 0) {
    ret = MLKEM768::encapsulate(ct, senderSecret, pk, sizeof(pk));
  }
  bootloader_random_disable();

  // Receiver: recover the shared secret from the ciphertext
  if (ret == 0) {
    ret = MLKEM768::decapsulate(receiverSecret, ct, sizeof(ct), sk,
                                sizeof(sk));
  }

  if (ret != 0) {
    Serial.printf("Failed: %d\n", ret);
  } else if (memcmp(senderSecret, receiverSecret,
                    sizeof(senderSecret)) == 0) {
    Serial.println("Both sides have the same 32-byte secret");
  }

  // Wipe what is secret
  MLKEM768::secureZero(sk, sizeof(sk));
  MLKEM768::secureZero(senderSecret, sizeof(senderSecret));
  MLKEM768::secureZero(receiverSecret, sizeof(receiverSecret));
}

void loop() {}
```

## API

### MLKEM512, MLKEM768, MLKEM1024

All methods are static. `src/MLKEM.h` documents each one.

```cpp
#include <MLKEM768.h>  // or <MLKEM512.h> or <MLKEM1024.h>

// Sizes, in bytes
MLKEM768::PUBLIC_KEY_SIZE     // 1184
MLKEM768::SECRET_KEY_SIZE     // 2400
MLKEM768::CIPHERTEXT_SIZE     // 1088
MLKEM768::SHARED_SECRET_SIZE  // 32
MLKEM768::SEED_SIZE           // 64

// A new key pair, with random numbers from the random source
int generateKeypair(uint8_t *pk, uint8_t *sk);

// The key pair of a seed: the same seed always gives the same key pair
int generateKeypairFromSeed(uint8_t *pk, uint8_t *sk,
                            const uint8_t *seed, size_t seedlen);

// A shared secret (ss), and the ciphertext (ct) that carries it to the
// owner of a public key
int encapsulate(uint8_t *ct, uint8_t *ss, const uint8_t *pk, size_t pklen);

// The shared secret of a ciphertext
int decapsulate(uint8_t *ss, const uint8_t *ct, size_t ctlen,
                const uint8_t *sk, size_t sklen);

// The input checks of FIPS 203, sections 7.2 and 7.3
int checkPublicKey(const uint8_t *pk, size_t pklen);
int checkSecretKey(const uint8_t *sk, size_t sklen);

// The public key that a secret key carries
int publicKeyFromSecretKey(uint8_t *pk, const uint8_t *sk, size_t sklen);

// Overwrite with zeros, in a way the compiler does not remove
void secureZero(void *ptr, size_t len);
```

The rules:

- **Return value.** 0 on success, a negative code on error. The compiler
  warns when a result is ignored.
- **Lengths.** Every input comes with its length. If it is not exactly the
  length of the parameter set, the call returns
  `MLKEM_ESP32_ERR_INVALID_LENGTH` before it asks for memory or for random
  numbers. Output buffers have no length argument: they must have the size
  of what they receive.
- **Outputs on error.** When a call returns an error, all its output buffers
  are zero, whatever the error.
- **An invalid ciphertext is not an error.** ML-KEM rejects implicitly: for
  a ciphertext of the right length that was altered, or made for another
  key, `decapsulate()` returns 0 and a shared secret that differs from the
  sender's. The two sides find out when the keys they derive do not work,
  so confirm the secret by using it.
- **Pointers** must be valid, and the buffers of one call must not overlap.
  This is not checked.

| Code | Value | Meaning |
| --- | --- | --- |
| `MLK_ERR_OUT_OF_MEMORY` | -2 | The working memory could not be allocated |
| `MLK_ERR_RNG_FAIL` | -3 | The random source failed |
| `MLK_ERR_INVALID_PK` | -4 | The public key is not a valid one (FIPS 203, section 7.2). Expected with a key that comes from outside |
| `MLK_ERR_INVALID_SK` | -5 | The secret key is damaged (FIPS 203, section 7.3) |
| `MLKEM_ESP32_ERR_INVALID_LENGTH` | -100 | An input does not have the length of its parameter set |

Some notes:

- The **seed** of `generateKeypairFromSeed()` is the values `d` and `z` of
  FIPS 203, Algorithm 16, one after the other. It is as secret as the
  secret key, and it must come from a good random source.
- `encapsulate()` checks the public key itself, and `decapsulate()` the
  secret key. `checkPublicKey()` is there to turn down a key early, for
  example before storing it.
- `checkSecretKey()` detects a damaged or truncated key. It does not prove
  that the secret part belongs to the public part.

### The random source and wiping

```cpp
// A random source: fill out[0..outlen) and return 0, or return non-zero
int mySource(uint8_t *out, size_t outlen, void *context);

mlkem::setRandomSource(mySource, context);  // nullptr: the default again
mlkem::secureZero(ptr, len);                // as MLKEM768::secureZero()
```

See [Random numbers](#random-numbers).

### The C API

The classes forward to a C API, `mlkem_esp32.h`, with one function for each
parameter set and operation: `mlkem_esp32_768_keypair()`,
`mlkem_esp32_768_encapsulate()`, `mlkem_esp32_768_decapsulate()` and so on,
with `mlkem_esp32_set_rng()` and `mlkem_esp32_secure_zero()`. The rules are
the same, and the header documents every function. Use it from C.

`mlkem_native_all.h` declares mlkem-native's own API for the three
parameter sets (`PQCP_MLKEM_NATIVE_MLKEM768_keypair()` and the rest), with
mlkem-native's rules: it takes no lengths, and checks none.

### Key storage

`MLKEM512_NVS`, `MLKEM768_NVS` and `MLKEM1024_NVS`: see
[Key storage in NVS](#key-storage-in-nvs).

## Examples

| Sketch | What it shows |
| --- | --- |
| [mlkem_simple](examples/mlkem_simple/) | The three steps with ML-KEM-768: key pair, encapsulation, decapsulation. |
| [mlkem_demo_arduino](examples/mlkem_demo_arduino/) | The same in a task of its own, with the time and the memory each step takes, and what the library answers to a tampered ciphertext, an invalid public key, a damaged secret key and a wrong length. |
| [mlkem_encrypt_message](examples/mlkem_encrypt_message/) | A message encrypted for the holder of a key pair: the shared secret goes through HKDF-SHA256 and the message is encrypted with AES-256-GCM, both with the Mbed TLS of the core. |
| [mlkem_nvs_storage](examples/mlkem_nvs_storage/) | A key pair that is created on the first start and loaded from NVS on the following ones. |
| [mlkem_random_source](examples/mlkem_random_source/) | Where the random numbers come from: the hardware generator with its entropy source, a source of the program's own registered with `mlkem::setRandomSource()`, and what the library does when the source fails. |
| [mlkem_test_vectors](examples/mlkem_test_vectors/) | A self-test that runs on the board: mlkem-native's known-answer test for the three parameter sets, whose output must have the SHA-256 that mlkem-native publishes, and 51 of the NIST ACVP cases. |

The examples need nothing but the core. Mbed TLS, which
`mlkem_encrypt_message` uses for HMAC and AES-GCM, is part of it, but each
generation of the core brings a different one: versions 2 and 3 offer
`mbedtls/md.h` and `mbedtls/gcm.h`, and version 4, in the core 4.0, only the
PSA Crypto API. `symmetric.cpp`, next to that sketch, holds both forms.

## Random numbers

Key generation and encapsulation draw random numbers, and both depend on
them: a key pair generated from predictable numbers is predictable, and so
is the shared secret of an encapsulation. Decapsulation draws none.

By default the library takes them from the ESP32 hardware generator,
`esp_fill_random()`. According to the
[ESP-IDF documentation](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/system/random.html),
it produces true random numbers only while at least one of these holds:

- Wi-Fi or Bluetooth is enabled.
- The SAR ADC entropy source has been enabled with
  `bootloader_random_enable()` and not yet disabled.

Otherwise its output is pseudo-random only. The library cannot tell which is
the case, and it never turns the radio or the entropy source on for you.
**Before you generate a key pair or encapsulate, make sure one of the two
holds.** With the radio off:

```cpp
#include <bootloader_random.h>

bootloader_random_enable();
int ret = MLKEM768::generateKeypair(pk, sk);
bootloader_random_disable();
```

Do not call `bootloader_random_enable()` while Wi-Fi, Bluetooth, the ADC or
(on the ESP32) I2S are in use, and call `bootloader_random_disable()` before
starting them. Every example turns the entropy source on in the first
statement of `setup()`.

The ESP32-P4 has no radio, so there only the entropy source counts; the
Wi-Fi of a companion chip on the same board does nothing for the generator
of the ESP32-P4. The
[documentation for that chip](https://docs.espressif.com/projects/esp-idf/en/stable/esp32p4/api-reference/system/random.html)
says that the entropy source is kept enabled when the program starts. On
the board measured it was not: with the cores 3.3.12 and 4.0.0, the
settings that `bootloader_random_enable()` turns on were off at the first
statement of `setup()`. Call it on the ESP32-P4 as on the other chips;
[docs/measurements.md](docs/measurements.md#the-entropy-source-of-the-esp32-p4)
has what was read.

To use another source, such as a DRBG or a secure element, register it. It
applies to the three parameter sets:

```cpp
// Fill out[0..outlen) and return 0; return non-zero on failure
int mySource(uint8_t *out, size_t outlen, void *context);

mlkem::setRandomSource(mySource, context);
```

The library uses the bytes as the source returns them, without judging
them. If the source fails, key generation and encapsulation return
`MLK_ERR_RNG_FAIL` (-3) and leave their outputs at zero.
`mlkem_esp32_default_rng()` is the default source, for a source of yours to
build on. The [mlkem_random_source](examples/mlkem_random_source/) example
shows both ways.

## Using it from several tasks

Tasks can call the library at the same time. The registered random source
and the optional allocation counters are shared across tasks. Follow these
rules for `mlkem::setRandomSource()`.

1. Call it before the tasks that use the library start. It is not
   synchronized with operations in progress.
2. The context you give it must stay valid for as long as any task may use
   the library.
3. Your source may be called by several tasks at once, and must cope with
   it, for example with a mutex around a DRBG.

The default source can be called from several tasks: `esp_fill_random()`
reads the register of the generator, takes no lock and keeps no buffer. One
detail, from the code of ESP-IDF 5.5: it waits a minimum time between two
reads of the register, so as not to draw entropy faster than the hardware
adds it, and that wait is not synchronized, so two processor cores that
read at the same moment can each take it as served. The library cannot
change that, because the rest of the firmware reads the same register. A
program that needs more than that registers a source of its own.

Each task needs its own stack and its own share of the heap; see below. The
NVS classes are not synchronized: do not use the same namespace from two
tasks at once.

## Memory and time

The figures were measured on an ESP32-S3, on an ESP32-C3 and on an
ESP32-P4, and were the same on the three chips and with every core unless a
range or a chip is given.
[docs/measurements.md](docs/measurements.md) has every figure and how it
was measured.

**Working memory.** Each call takes it from the internal heap for the
length of the call, and wipes it before releasing it. It never comes from
external PSRAM, because it holds secrets.

| Heap taken, bytes | ML-KEM-512 | ML-KEM-768 | ML-KEM-1024 |
| --- | --- | --- | --- |
| Key generation | 5,924 | 10,276 | 15,652 |
| Encapsulation | 8,592 | 13,456 | 19,344 |
| Decapsulation | 9,360 | 14,544 | 20,912 |
| Largest single block | 2,048 | 4,608 | 8,192 |

If the heap does not have it, the call returns `MLK_ERR_OUT_OF_MEMORY` (-2)
and leaves nothing allocated. The heap must have the largest block in one
piece.

**Stack.** An operation used up to 4,556 bytes of the stack of its task on
the ESP32-S3, up to 4,064 on the ESP32-C3 and up to 4,084 on the ESP32-P4.
A stack of 8,192 bytes, which
is what the task of `setup()` and `loop()` has, is enough: tasks of that
size ran every operation, one alone and two at once, and were left with at
least 3,500 bytes they never used. A task with too little stack crashes; it
does not get an error.

**Your buffers.** They are yours to place:

| Bytes | ML-KEM-512 | ML-KEM-768 | ML-KEM-1024 |
| --- | --- | --- | --- |
| Public key | 800 | 1,184 | 1,568 |
| Secret key | 1,632 | 2,400 | 3,168 |
| Ciphertext | 768 | 1,088 | 1,568 |
| All three | 3,200 | 4,672 | 6,304 |

As local variables of `setup()` or `loop()` they come on top of the 4,556
bytes above, and with ML-KEM-768 and ML-KEM-1024 that is more than a stack
of 8,192 bytes holds. Make them `static` or global, or run in a task whose
stack has room for both.

**Time.** One operation, with the radio off; the range is over the cores
that ran on the chip. On the ESP32-S3, at 240 MHz:

| | ML-KEM-512 | ML-KEM-768 | ML-KEM-1024 |
| --- | --- | --- | --- |
| Key generation | 3.2 to 3.5 ms | 5.1 to 5.6 ms | 7.5 to 8.2 ms |
| Encapsulation | 3.8 to 4.2 ms | 5.8 to 6.3 ms | 8.4 to 9.1 ms |
| Decapsulation | 4.5 to 4.9 ms | 6.8 to 7.5 ms | 9.9 to 10.6 ms |

On the ESP32-C3, at 160 MHz:

| | ML-KEM-512 | ML-KEM-768 | ML-KEM-1024 |
| --- | --- | --- | --- |
| Key generation | 4.1 to 4.5 ms | 6.8 to 7.4 ms | 10.1 to 11.0 ms |
| Encapsulation | 5.0 to 5.5 ms | 7.7 to 8.4 ms | 11.5 to 12.3 ms |
| Decapsulation | 6.2 to 6.8 ms | 9.4 to 10.1 ms | 13.8 to 14.6 ms |

On the ESP32-P4, at 400 MHz:

| | ML-KEM-512 | ML-KEM-768 | ML-KEM-1024 |
| --- | --- | --- | --- |
| Key generation | 2.4 to 2.6 ms | 3.3 to 3.6 ms | 4.5 to 4.9 ms |
| Encapsulation | 2.2 to 2.4 ms | 3.2 to 3.5 ms | 4.4 to 4.8 ms |
| Decapsulation | 2.2 to 2.4 ms | 3.3 to 3.6 ms | 4.7 to 5.2 ms |

A call returns when the operation is done; it computes all that time.

**Build options.** They apply to the whole build, the library and the
sketch. With PlatformIO, set them with `build_flags`; with arduino-cli, with
`--build-property compiler.cpp.extra_flags=...` and
`--build-property compiler.c.extra_flags=...`, both.

| Option | Effect |
| --- | --- |
| `-DMLKEM_ESP32_USE_STACK` | The working memory comes from the stack of the calling task and nothing from the heap, which is how mlkem-native works by default. An operation then needs up to 13,724 bytes of stack for ML-KEM-512, 18,908 for ML-KEM-768 and 25,276 for ML-KEM-1024. Tasks with 17,344, 22,528 and 28,896 bytes, which is 8,192 plus the working memory of the parameter set, were left with at least 3,468 bytes never used. |
| `-DMLK_CONFIG_SERIAL_FIPS202_ONLY` | An option of mlkem-native: it computes Keccak one state at a time instead of four. On the three chips measured an operation took about 2,000 bytes less stack. It took no more time on the ESP32-S3 and on the ESP32-C3; on the ESP32-P4, up to 2% more with ML-KEM-1024. It is off because mlkem-native says to enable it only when it is needed. |
| `-DMLKEM_ESP32_ALLOC_STATS` | Measures working memory across all tasks. Run one task at a time for per-operation figures. See `mlkem_esp32.h`. Incompatible with `MLKEM_ESP32_USE_STACK`. |

## Key storage in NVS

`MLKEM512_NVS`, `MLKEM768_NVS` and `MLKEM1024_NVS` keep one key pair per
NVS namespace.

```cpp
#include <MLKEM768.h>
#include <MLKEM768_NVS.h>

static uint8_t pk[MLKEM768::PUBLIC_KEY_SIZE];
static uint8_t sk[MLKEM768::SECRET_KEY_SIZE];

// The key pair of the device: made on the first start, loaded afterwards
bool loadOrCreate() {
  mlkem::NvsError error;
  bool ok = MLKEM768_NVS::loadKeypair("mlkem", pk, sk, &error);
  if (!ok && error == mlkem::NvsError::NOT_FOUND) {
    ok = MLKEM768_NVS::generateAndSave("mlkem", pk, sk, &error);
  }
  if (!ok) {
    Serial.println(mlkem::nvsErrorText(error));
  }
  return ok;
}
```

All methods are static, and `src/MLKEM_NVS.h` documents each one:

```cpp
bool generateAndSave(const char *ns, uint8_t *pk, uint8_t *sk,
                     mlkem::NvsError *error = nullptr);
bool saveSeed(const char *ns, const uint8_t *seed, size_t seedlen,
              mlkem::NvsError *error = nullptr);
bool saveKeypair(const char *ns, const uint8_t *pk, size_t pklen,
                 const uint8_t *sk, size_t sklen,
                 mlkem::NvsError *error = nullptr);
bool loadKeypair(const char *ns, uint8_t *pk, uint8_t *sk,
                 mlkem::NvsError *error = nullptr);
bool loadPublicKey(const char *ns, uint8_t *pk,
                   mlkem::NvsError *error = nullptr);
bool hasKeypair(const char *ns);
bool eraseKeypair(const char *ns, mlkem::NvsError *error = nullptr);
```

`hasKeypair()` is a presence check and can also return `false` on an access
error. Use `loadKeypair()` to distinguish a missing key (`NOT_FOUND`) from
an opening error (`CANNOT_OPEN`), a read error (`READ_FAILED`) or an invalid
record. The other methods return `true` on success and zero their outputs
on failure. Use `mlkem::nvsErrorText(error)` for the reason.

The example creates a key whenever NVS reports it missing. If the device
must keep its identity, provision the key separately and treat a missing
key on subsequent boots as a recovery event.

**What is stored.** A single record with a CRC: the 64-byte seed for a key
pair made by `generateAndSave()` or stored with `saveSeed()`, or the secret
key for one stored with `saveKeypair()`, which has no seed. The public key
is not stored; loading gives it back, so the two always belong together.
`saveKeypair()` stores a pair only after checking that the public key is
the one the secret key carries and that the two work together. The format
is in [docs/nvs-format.md](docs/nvs-format.md).

**Replacing a key pair never gives a mix.** A key pair is one record, so
loading gives one whole key pair or an error. An ESP32-S3, an ESP32-C3 and
an ESP32-P4 were reset at random moments while they replaced key pairs,
more than 2,800 times in all, and no record was ever found damaged or
mixed.

**But a reset in the middle of a replacement can leave no key pair at
all**, with the cores 3.3.12 and 4.0.0. The design expects the previous key
pair or the new one to be there, and with core 2.0.17 one of them always
was, in 500 resets on the ESP32-C3. With the cores 3.3.12 and 4.0.0 the
record was gone after 3 of 250 resets; with core 4.0.0 and the `nvs`
partition erased before the test, after none of 980: it depends on what
else NVS holds. The
cause is in the NVS of ESP-IDF v5.5 and v6.1, not in the chip or in the
record: when it starts after a replacement that was cut short, it can erase
the old value, which was whole. Espressif has a report of it,
[issue 19212 of ESP-IDF](https://github.com/espressif/esp-idf/issues/19212),
and on 10 December 2026 no version had the fix.
[docs/measurements.md](docs/measurements.md#key-storage-in-nvs) has the
runs and the cause.

**And on the ESP32-P4 a reset left a save refused and no key pair**, twice
in 522 resets, with the cores 3.3.12 and 4.0.0. There the reset stopped the
erase of a flash page that NVS was reclaiming. When NVS started again it
found the page blank and used it without erasing it. What a later save
wrote there did not read back right, so the save answered
`NvsError::WRITE_FAILED`, and by then NVS had erased the previous key pair.
Such a page stays unreliable until NVS erases it again: the save that fails
is not the one that was cut, and it can come after a restart. Whether a
reset stops an erase on other boards was not checked. A power cut stops one
on any board.

So do not let a stored key pair be the only copy while it is being
replaced. Keep the new one, or what makes it again, until `saveKeypair()`,
`saveSeed()` or `generateAndSave()` has returned true. If one of them
returns false with `NvsError::WRITE_FAILED`, the previous key pair may be
gone as well: load to see what is stored, and save again. And be ready for
`NvsError::NOT_FOUND` on the start after a save that was cut short. The
first save into an empty namespace has no previous key pair to lose. All of
this is about resets; power cuts have not been tested.

**Space.** NVS writes the new value before it erases the old one, so
replacing a record needs room for both. A save first compares the free NVS
entries with what its record needs; with fewer, it fails with
`NvsError::NO_SPACE` and the previous key pair stays in place.

| Record | Size | Free NVS entries a save asks for |
| --- | --- | --- |
| Seed, any parameter set | 78 B | 132 |
| Secret key, ML-KEM-512 | 1,646 B | 181 |
| Secret key, ML-KEM-768 | 2,414 B | 205 |
| Secret key, ML-KEM-1024 | 3,182 B | 229 |

Those counts include the page of 126 entries that NVS keeps for itself. The
default `nvs` partition of the core is 20 KB, five pages of 126 entries,
shared with Wi-Fi and other libraries. Prefer `generateAndSave()`: its
record is 21 to 41 times smaller.

**Time and memory.** Loading a key pair stored as its seed generates it
again: the `mlkem_nvs_storage` example generated and stored an ML-KEM-768
key pair in 6 to 10 ms and loaded it in 3 to 8 ms, depending on the chip. On
top of the cryptographic working memory, the NVS classes request at most
3,246 bytes of internal heap for their own buffers and wipe them before
release. This peak occurs when loading only the public key from an ML-KEM-1024
seed. Loading it from a stored secret key needs only the 3,182-byte record.

**Not encrypted by default.** NVS is plain flash unless
[NVS encryption](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/storage/nvs_encryption.html)
is enabled. ESP32 flash encryption does not cover NVS; it has to be enabled
separately. Without it, anyone who can read the flash can read the key.

**Erasing is not secure erase.** `eraseKeypair()` removes the NVS entry. The
bytes stay in flash until NVS reuses the page.

## Security

What mlkem-native says about its own code, and what has been checked on an
ESP32. The two are not the same thing.

**Timing.** mlkem-native's C code is hardened against timing side channels,
including the ones a compiler introduces, such as KyberSlash and clangover,
through barriers and constant-time patterns. mlkem-native tests the absence
of secret-dependent branches, memory accesses and variable-latency
instructions with `valgrind`, with several compilers and options, on its
own platforms. That test has not been run on the code the ESP32 compilers
generate.

**That hardening assumes that multiplying two 32-bit values, with a 32-bit
or a 64-bit result, takes the same time whatever the values**, and
mlkem-native warns that some processors do not provide that. This is what
was found:

- **ESP32-S3**, chip revision v0.2, with the library compiled by GCC 8.4.0,
  14.2.0 and 15.2.0 (the cores 2.0.17, 3.3.12 and 4.0.0), optimized for
  size as PlatformIO and arduino-cli do: every multiplication instruction in
  the compiled library took the same number of cycles for the 18 pairs of
  operands tried, and the compiled library has no division instruction and
  calls no arithmetic routine of the compiler's runtime.
- **ESP32-C3**, chip revision v0.4, with the same compilers and options: the
  same result for its multiplication instructions, `mul` and `mulhu`, and
  no call to an arithmetic routine of the compiler's runtime. Its builds
  also have division instructions, which on many processors take a time
  that depends on the operands, and whose time was not measured; they
  divide values that are public.
- **ESP32-P4**, chip revision v3.2, with GCC 14.2.0 and 15.2.0 (the cores
  3.3.12 and 4.0.0): the same multiplication and division instructions as
  the ESP32-C3, and no call to an arithmetic routine of the compiler's
  runtime. With core 4.0.0 every multiplication instruction took the same
  number of cycles for the 18 pairs. With core 3.3.12, runs of 1000 calls
  differed by 1 to 4 cycles between pairs of operands, and not always for
  the same pairs. That is less than the 1000 cycles that one multiplication
  taking a cycle more would add, so it is not the time of a multiplication,
  but what it is was not found. With core 4.0.0 the library is also built
  with bit-manipulation instructions of this chip, such as `andn` and
  `sh1add`, whose time was not measured.
- **ESP32**: not measured. Its builds have the same instructions as those
  of the ESP32-S3.

This is a measurement, not a proof, and it says nothing about another chip,
another compiler or other options.

**Secrets in memory.** mlkem-native wipes its intermediate buffers before
it returns, and this library wipes the working memory it takes from the
heap. That does not remove every trace of secret data from the stack. Wipe
your own secret keys, seeds and shared secrets with `secureZero()`, not with
`memset()`, which the compiler may remove.

**Out of scope.** mlkem-native targets timing side channels only. Power and
electromagnetic analysis, microarchitectural side channels and fault
injection are out of its scope, and of this library's.

**Formal verification.** mlkem-native proves with CBMC that its C code has
no memory overflow and no integer overflow. Those proofs are run on 64-bit
systems only and, as mlkem-native states in its `SOUNDNESS.md`, do not
transfer to 32-bit systems. The ESP32 is a 32-bit system, so they do not
apply here. What there is instead is tests: mlkem-native runs its functional
tests on 16-bit, 32-bit and 64-bit platforms, and this project runs
mlkem-native's tests and the official vectors as a 32-bit program on a PC,
and mlkem-native's known-answer test on the board. The code of the port
itself, which is the API, the random source, the allocator and the NVS
classes, is not formally verified.

**Not FIPS validated.** The library implements FIPS 203 and passes the NIST
test vectors. It is not a validated module.

**The rest is yours.** The random numbers
([Random numbers](#random-numbers)); who a public key belongs to
([About ML-KEM](#about-ml-kem)); and the confidentiality of a key stored in
flash ([Key storage in NVS](#key-storage-in-nvs)).

## Tests

The tests are in the repository; the package that is installed holds only
the library and its examples.

### On a PC

```
test/host/run.sh
```

Needs Linux, a C compiler, a C++ compiler, binutils, Python 3, git and zip.
It checks that the vendored code is untouched and that the sanitizers of the
toolchain do stop a faulty program, and then, under AddressSanitizer and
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
- tests the NVS classes against a stand-in for the ESP-IDF NVS API.
  Every save and every erase is cut off at each of its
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

[docs/device-test.md](docs/device-test.md) is the procedure for the tests
that need a board, and [docs/measurements.md](docs/measurements.md) what its
last run found: the time, the stack and the heap of each operation, how long
the multiplications of the processor take, and what the key storage does
when the board is reset in the middle of a save.

That run was on an ESP32-S3 and on an ESP32-C3, with each of the three
cores, and on an ESP32-P4, with the cores 3.3.12 and 4.0.0 and built with
arduino-cli. The ESP32 has not run it, and the key storage was tested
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
   previous release and the revision of mlkem-native. The lines of each
   paragraph of the section are joined into one, because GitHub shows
   every line break of the notes of a release.
4. The next commit raises the version in both manifests and starts a new
   `## Unreleased` section.

The script looks at what exists and takes the release to its complete
state, so a run that fails half way is repaired by running the job again. A
push that changes nothing of this publishes nothing.

The ZIP of a release is the file that `scripts/package.sh` writes in a clean
checkout of its tag, byte for byte, so anybody can build it again and
compare it with `SHA256SUMS`.

## Upstream code

The portable C implementation and its license are in
[`src/mlkem-native/`](src/mlkem-native/). The public include paths are
unchanged. Use `#include <mlkem_native.h>` for the upstream API.

[Upstream notes](upstream/UPSTREAM.md) describe the imported revision, the
ESP32 port and the update procedure. The [manifest](upstream/UPSTREAM.sha256)
lists the local and original paths and SHA-256 hashes of the imported files.

## License

Apache-2.0; see [LICENSE](LICENSE). The vendored mlkem-native code is
licensed Apache-2.0 OR ISC OR MIT, and its files keep their headers; see
[the upstream license](src/mlkem-native/LICENSE.mlkem-native).

## Links

- [FIPS 203](https://csrc.nist.gov/pubs/fips/203/final), the standard
- [mlkem-native](https://github.com/pq-code-package/mlkem-native), the
  implementation this library is built on
- [mldsa-esp32](https://github.com/NeuraiProject/mldsa-esp32), ML-DSA
  signatures for ESP32
- [Changelog](CHANGELOG.md)
