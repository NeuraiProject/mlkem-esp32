/*
 * mlkem_esp32.h - the C API of the ESP32 port of ML-KEM (FIPS 203)
 *
 * One function per parameter set and operation, on top of mlkem-native:
 *
 *   mlkem_esp32_<level>_keypair                     generate a key pair
 *   mlkem_esp32_<level>_keypair_from_seed           ... from a 64-byte seed
 *   mlkem_esp32_<level>_encapsulate                 ciphertext + shared secret
 *   mlkem_esp32_<level>_decapsulate                 shared secret
 *   mlkem_esp32_<level>_check_public_key            FIPS 203, section 7.2
 *   mlkem_esp32_<level>_check_secret_key            FIPS 203, section 7.3
 *   mlkem_esp32_<level>_public_key_from_secret_key
 *
 * with <level> = 512, 768 or 1024, plus the random source and secure wiping.
 * Usable from C and C++. The MLKEM512, MLKEM768 and MLKEM1024 classes
 * forward to these functions and add nothing of their own.
 *
 * FIPS 203 calls the public key "encapsulation key" and the secret key
 * "decapsulation key". The names pk and sk are mlkem-native's.
 *
 * Rules
 * -----
 * The functions follow mlkem-native's conventions (mlkem_native.h and
 * API-CONVENTIONS.md in mlkem-native):
 *
 * - They return 0 on success and a negative code on error. Always check it:
 *   the compiler warns when a result is ignored.
 *
 *     MLK_ERR_INVALID_PK      the public key failed the check of FIPS 203,
 *                             section 7.2. Expected with untrusted input.
 *     MLK_ERR_INVALID_SK      the secret key failed the check of FIPS 203,
 *                             section 7.3. Expected with untrusted input.
 *     MLK_ERR_OUT_OF_MEMORY   the working memory could not be allocated.
 *     MLK_ERR_RNG_FAIL        the random source failed.
 *
 * - An invalid ciphertext is not an error. ML-KEM rejects implicitly: a
 *   ciphertext of the right length that was not made for the secret key, or
 *   was altered, decapsulates to 0 and a pseudorandom shared secret that
 *   differs from the sender's. The two sides find out when the key they
 *   derive from it does not work.
 *
 * - Pointers must be valid, and the buffers of one call must not overlap.
 *   This is not checked.
 *
 * and add the two things mlkem-native leaves to its caller:
 *
 * - Lengths. Every input comes with its length, which is checked before
 *   anything else. If it is not exactly the length of the parameter set the
 *   function returns MLKEM_ESP32_ERR_INVALID_LENGTH without asking for
 *   memory or randomness. Output buffers have no length: they must have
 *   the size given for each one below.
 *
 * - Outputs on error. When a function returns an error, all its output
 *   buffers are zero, whatever the error and wherever it happened.
 *
 * Sizes, in bytes (from mlkem_native.h):
 *
 *                    public key       secret key       ciphertext
 *   ML-KEM-512        800              1632             768
 *   ML-KEM-768       1184              2400            1088
 *   ML-KEM-1024      1568              3168            1568
 *                    MLKEM<level>_    MLKEM<level>_    MLKEM<level>_
 *                    PUBLICKEYBYTES   SECRETKEYBYTES   CIPHERTEXTBYTES
 *
 *   shared secret   32   MLKEM_BYTES
 *   seed            64   MLKEM_ESP32_SEEDBYTES
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef MLKEM_ESP32_H
#define MLKEM_ESP32_H

#include <stddef.h>
#include <stdint.h>

/* Sizes, error codes and mlkem-native's own API for the three levels. */
#include "mlkem_native_all.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * An input does not have the length its parameter set requires. The only
 * error code the port adds; mlkem-native's own are -1 to -6.
 */
#define MLKEM_ESP32_ERR_INVALID_LENGTH (-100)

/*
 * Size of the seed of keypair_from_seed: the values d and z of FIPS 203,
 * Algorithm 16, one after the other. It is the "coins" input of
 * mlkem-native's keypair_derand.
 */
#define MLKEM_ESP32_SEEDBYTES (2 * MLKEM_SYMBYTES)

#if defined(__GNUC__) || defined(__clang__)
#define MLKEM_ESP32_MUST_CHECK __attribute__((warn_unused_result))
#else
#define MLKEM_ESP32_MUST_CHECK
#endif

/******************************* Operations ********************************/

/*
 * The seven operations, described here for ML-KEM-768. The functions for
 * ML-KEM-512 and ML-KEM-1024 below are the same with their own sizes.
 */

/*
 * Generate a key pair with randomness from the random source.
 *
 * pk: output, MLKEM768_PUBLICKEYBYTES bytes
 * sk: output, MLKEM768_SECRETKEYBYTES bytes
 *
 * Errors: MLK_ERR_RNG_FAIL, MLK_ERR_OUT_OF_MEMORY. On error pk and sk are
 * zero.
 */
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_768_keypair(uint8_t *pk, uint8_t *sk);

/*
 * Generate a key pair from a seed. The same seed always gives the same key
 * pair, so the seed is as secret as the secret key, and it must come from a
 * good random source.
 *
 * pk:      output, MLKEM768_PUBLICKEYBYTES bytes
 * sk:      output, MLKEM768_SECRETKEYBYTES bytes
 * seed:    MLKEM_ESP32_SEEDBYTES bytes
 * seedlen: length of seed
 *
 * Errors: MLKEM_ESP32_ERR_INVALID_LENGTH, MLK_ERR_OUT_OF_MEMORY. On error pk
 * and sk are zero.
 */
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_768_keypair_from_seed(uint8_t *pk, uint8_t *sk,
                                      const uint8_t *seed, size_t seedlen);

/*
 * Make a shared secret and the ciphertext that carries it to the owner of
 * a public key, with randomness from the random source.
 *
 * ct:    output, MLKEM768_CIPHERTEXTBYTES bytes
 * ss:    output, MLKEM_BYTES bytes
 * pk:    the public key of the other side
 * pklen: length of pk
 *
 * Errors: MLKEM_ESP32_ERR_INVALID_LENGTH, MLK_ERR_INVALID_PK,
 * MLK_ERR_RNG_FAIL, MLK_ERR_OUT_OF_MEMORY. On error ct and ss are zero.
 */
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_768_encapsulate(uint8_t *ct, uint8_t *ss, const uint8_t *pk,
                                size_t pklen);

/*
 * Recover the shared secret from a ciphertext.
 *
 * ss:    output, MLKEM_BYTES bytes
 * ct:    the ciphertext received
 * ctlen: length of ct
 * sk:    the secret key
 * sklen: length of sk
 *
 * Returns 0 for every ciphertext of the right length: see "An invalid
 * ciphertext is not an error" above.
 *
 * Errors: MLKEM_ESP32_ERR_INVALID_LENGTH, MLK_ERR_INVALID_SK,
 * MLK_ERR_OUT_OF_MEMORY. On error ss is zero.
 */
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_768_decapsulate(uint8_t *ss, const uint8_t *ct, size_t ctlen,
                                const uint8_t *sk, size_t sklen);

/*
 * Check a public key received from somewhere else: its length, and that it
 * is the encoding FIPS 203 requires (section 7.2, "modulus check").
 * encapsulate() makes this check itself; use this function to reject a key
 * early, for example before storing it.
 *
 * Errors: MLKEM_ESP32_ERR_INVALID_LENGTH, MLK_ERR_INVALID_PK,
 * MLK_ERR_OUT_OF_MEMORY.
 */
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_768_check_public_key(const uint8_t *pk, size_t pklen);

/*
 * Check a secret key read from storage: its length, and that the hash it
 * carries is the hash of the public key it carries (FIPS 203, section 7.3,
 * "hash check"). decapsulate() makes this check itself.
 *
 * This detects a damaged or truncated key. It does not prove that the
 * secret part belongs to the public part.
 *
 * Errors: MLKEM_ESP32_ERR_INVALID_LENGTH, MLK_ERR_INVALID_SK,
 * MLK_ERR_OUT_OF_MEMORY.
 */
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_768_check_secret_key(const uint8_t *sk, size_t sklen);

/*
 * Copy out the public key that a secret key carries, after checking the
 * secret key as check_secret_key() does. A secret key of ML-KEM contains
 * its public key (FIPS 203, Algorithm 16): nothing is computed.
 *
 * pk:    output, MLKEM768_PUBLICKEYBYTES bytes
 * sk:    the secret key
 * sklen: length of sk
 *
 * Errors: MLKEM_ESP32_ERR_INVALID_LENGTH, MLK_ERR_INVALID_SK,
 * MLK_ERR_OUT_OF_MEMORY. On error pk is zero.
 */
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_768_public_key_from_secret_key(uint8_t *pk, const uint8_t *sk,
                                               size_t sklen);

/* ML-KEM-512 */
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_512_keypair(uint8_t *pk, uint8_t *sk);
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_512_keypair_from_seed(uint8_t *pk, uint8_t *sk,
                                      const uint8_t *seed, size_t seedlen);
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_512_encapsulate(uint8_t *ct, uint8_t *ss, const uint8_t *pk,
                                size_t pklen);
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_512_decapsulate(uint8_t *ss, const uint8_t *ct, size_t ctlen,
                                const uint8_t *sk, size_t sklen);
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_512_check_public_key(const uint8_t *pk, size_t pklen);
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_512_check_secret_key(const uint8_t *sk, size_t sklen);
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_512_public_key_from_secret_key(uint8_t *pk, const uint8_t *sk,
                                               size_t sklen);

/* ML-KEM-1024 */
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_1024_keypair(uint8_t *pk, uint8_t *sk);
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_1024_keypair_from_seed(uint8_t *pk, uint8_t *sk,
                                       const uint8_t *seed, size_t seedlen);
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_1024_encapsulate(uint8_t *ct, uint8_t *ss, const uint8_t *pk,
                                 size_t pklen);
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_1024_decapsulate(uint8_t *ss, const uint8_t *ct, size_t ctlen,
                                 const uint8_t *sk, size_t sklen);
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_1024_check_public_key(const uint8_t *pk, size_t pklen);
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_1024_check_secret_key(const uint8_t *sk, size_t sklen);
MLKEM_ESP32_MUST_CHECK
int mlkem_esp32_1024_public_key_from_secret_key(uint8_t *pk,
                                                const uint8_t *sk,
                                                size_t sklen);

/****************************** Random source ******************************/

/*
 * A random source: fill out[0..outlen) with random bytes.
 *
 * context is the pointer given to mlkem_esp32_set_rng().
 *
 * Returns 0 on success. Any other value makes the operation that asked for
 * randomness fail with MLK_ERR_RNG_FAIL.
 */
typedef int (*mlkem_esp32_rng_t)(uint8_t *out, size_t outlen, void *context);

/*
 * Use rng for every later key generation and encapsulation, for the three
 * parameter sets. NULL restores the default source.
 *
 * The library does not judge the quality of what the source returns: a
 * source that returns predictable bytes gives predictable keys and
 * predictable shared secrets.
 *
 * Three conditions when several tasks use the library:
 *
 * - Call this function before those tasks start. It is not synchronized
 *   with operations in progress.
 * - context must stay valid for as long as any task may use the library.
 * - rng may be called by several tasks at the same time and must cope with
 *   it, for example with a mutex around a DRBG.
 */
void mlkem_esp32_set_rng(mlkem_esp32_rng_t rng, void *context);

/*
 * The default source: esp_fill_random(), which never fails. It is truly
 * random only while Wi-Fi or Bluetooth is enabled, or while the SAR ADC
 * entropy source is enabled with bootloader_random_enable(). The library
 * enables none of them. context is ignored.
 *
 * Tasks may call it at the same time: esp_fill_random() takes no lock and
 * keeps no buffer. src/esp32/mlkem_esp32_rng.c has the details.
 *
 * Exposed so that a source of your own can build on it.
 */
int mlkem_esp32_default_rng(uint8_t *out, size_t outlen, void *context);

/*
 * What the library calls to get randomness: the registered source, or the
 * default one.
 *
 *   int mlkem_esp32_randombytes(uint8_t *out, size_t outlen);
 *
 * Returns 0 on success, and when outlen is 0. Returns -1 if out is NULL
 * with outlen > 0, or if the source fails; out is then zero.
 *
 * Declared in mlkem_native_config.h, which is where the core is told to
 * use it and which this header includes.
 */

/****************************** Secure wiping ******************************/

/*
 * Overwrite len bytes at ptr with zeros, in a way the compiler does not
 * remove. Use it instead of memset() to wipe secret keys, seeds and shared
 * secrets: a memset() of a buffer that is not read again can be optimized
 * away.
 */
void mlkem_esp32_secure_zero(void *ptr, size_t len);

/************************** Allocator statistics ***************************/

#if defined(MLKEM_ESP32_ALLOC_STATS)
#if defined(MLKEM_ESP32_USE_STACK)
#error MLKEM_ESP32_ALLOC_STATS measures the heap allocator, which MLKEM_ESP32_USE_STACK removes
#endif
/*
 * Measurements of the working memory, for builds with
 * -DMLKEM_ESP32_ALLOC_STATS. Two different figures:
 *
 * - Bytes requested: the most bytes the core had on request at once, each
 *   request rounded up to the core's alignment. This is what mlkem-native
 *   declares in MLK_TOTAL_ALLOC_<level>_{KEYPAIR,ENCAPS,DECAPS}, and it
 *   must match exactly.
 * - Heap consumed: how far the free internal heap fell below its level at
 *   the last reset, sampled after each allocation. It includes the heap's
 *   own headers and alignment padding, so it is larger, and it depends on
 *   the ESP-IDF version. It only means something while nothing else
 *   allocates: one task, radio off.
 *
 * The counters are shared across tasks. Updates and individual reads are
 * synchronized. Reset and sample between operations with other tasks idle
 * to measure one operation in isolation.
 */
void mlkem_esp32_alloc_stats_reset(void);
size_t mlkem_esp32_alloc_requested_peak(void);
size_t mlkem_esp32_alloc_largest_request(void);
size_t mlkem_esp32_alloc_heap_peak(void);
#endif /* MLKEM_ESP32_ALLOC_STATS */

#ifdef __cplusplus
}
#endif

#endif /* MLKEM_ESP32_H */
