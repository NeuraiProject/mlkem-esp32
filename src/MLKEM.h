/*
 * MLKEM.h - Arduino-friendly C++ wrapper for ML-KEM, shared by all levels
 *
 * mlkem::Variant<L> names the operations once. MLKEM512.h, MLKEM768.h and
 * MLKEM1024.h name the three parameter sets; include those in a sketch.
 *
 * The classes add nothing to the C API of mlkem_esp32.h: every method
 * forwards to the function of its parameter set. The rules are the ones
 * described there:
 *
 * - 0 on success, a negative code on error, and the compiler warns when a
 *   result is ignored.
 * - Every input comes with its length. A wrong length gives
 *   MLKEM_ESP32_ERR_INVALID_LENGTH before any work is done.
 * - When a method returns an error, all its outputs are zero.
 * - A ciphertext of the right length never gives an error: if it is not
 *   valid, decapsulate() returns 0 and a shared secret that differs from the
 *   sender's.
 *
 * Copyright (c) Asimov / NeuraiProject
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef MLKEM_WRAPPER_H
#define MLKEM_WRAPPER_H

#include <stddef.h>
#include <stdint.h>

#include "mlkem_esp32.h"

namespace mlkem {

/*
 * A random source: fills a buffer with random bytes and returns 0, or
 * returns non-zero to make the operation fail with MLK_ERR_RNG_FAIL.
 * See mlkem_esp32.h.
 */
typedef mlkem_esp32_rng_t RandomSource;

/*
 * Use source for every later key generation and encapsulation, for all
 * parameter sets. nullptr restores the default, esp_fill_random().
 *
 * Call it before other tasks use the library. context must stay valid while
 * they do, and source must cope with calls from several tasks at once.
 */
inline void setRandomSource(RandomSource source, void *context = nullptr) {
  mlkem_esp32_set_rng(source, context);
}

/*
 * Overwrite len bytes at ptr with zeros, in a way the compiler does not
 * remove. Use it to wipe secret keys, seeds and shared secrets; a memset()
 * of a buffer that is not read again can be optimized away.
 */
inline void secureZero(void *ptr, size_t len) {
  mlkem_esp32_secure_zero(ptr, len);
}

/* Binding<L>: the sizes and C functions of parameter set L, spelled out for
 * each one rather than computed, so that a missing level fails to compile. */
template <unsigned L>
struct Binding;

#define MLKEM_BINDING(L)                                                       \
  template <>                                                                  \
  struct Binding<L> {                                                          \
    enum : size_t {                                                            \
      PUBLIC_KEY_BYTES = MLKEM##L##_PUBLICKEYBYTES,                            \
      SECRET_KEY_BYTES = MLKEM##L##_SECRETKEYBYTES,                            \
      CIPHERTEXT_BYTES = MLKEM##L##_CIPHERTEXTBYTES                            \
    };                                                                         \
    static int keypair(uint8_t *pk, uint8_t *sk) {                             \
      return mlkem_esp32_##L##_keypair(pk, sk);                                \
    }                                                                          \
    static int keypairFromSeed(uint8_t *pk, uint8_t *sk, const uint8_t *seed,  \
                               size_t seedlen) {                               \
      return mlkem_esp32_##L##_keypair_from_seed(pk, sk, seed, seedlen);       \
    }                                                                          \
    static int encapsulate(uint8_t *ct, uint8_t *ss, const uint8_t *pk,        \
                           size_t pklen) {                                     \
      return mlkem_esp32_##L##_encapsulate(ct, ss, pk, pklen);                 \
    }                                                                          \
    static int decapsulate(uint8_t *ss, const uint8_t *ct, size_t ctlen,       \
                           const uint8_t *sk, size_t sklen) {                  \
      return mlkem_esp32_##L##_decapsulate(ss, ct, ctlen, sk, sklen);          \
    }                                                                          \
    static int checkPublicKey(const uint8_t *pk, size_t pklen) {               \
      return mlkem_esp32_##L##_check_public_key(pk, pklen);                    \
    }                                                                          \
    static int checkSecretKey(const uint8_t *sk, size_t sklen) {               \
      return mlkem_esp32_##L##_check_secret_key(sk, sklen);                    \
    }                                                                          \
    static int publicKeyFromSecretKey(uint8_t *pk, const uint8_t *sk,          \
                                      size_t sklen) {                          \
      return mlkem_esp32_##L##_public_key_from_secret_key(pk, sk, sklen);      \
    }                                                                          \
  };

MLKEM_BINDING(512)
MLKEM_BINDING(768)
MLKEM_BINDING(1024)
#undef MLKEM_BINDING

template <unsigned L>
class Variant {
 public:
  static constexpr unsigned PARAMETER_SET = L;
  static constexpr size_t PUBLIC_KEY_SIZE = Binding<L>::PUBLIC_KEY_BYTES;
  static constexpr size_t SECRET_KEY_SIZE = Binding<L>::SECRET_KEY_BYTES;
  static constexpr size_t CIPHERTEXT_SIZE = Binding<L>::CIPHERTEXT_BYTES;
  static constexpr size_t SHARED_SECRET_SIZE = MLKEM_BYTES;
  static constexpr size_t SEED_SIZE = MLKEM_ESP32_SEEDBYTES;

  /*
   * Generate a new key pair. The public key (FIPS 203: encapsulation key)
   * goes to whoever will send you a secret; the secret key (decapsulation
   * key) stays here.
   *
   * pk: output buffer of PUBLIC_KEY_SIZE bytes
   * sk: output buffer of SECRET_KEY_SIZE bytes
   *
   * Returns 0 on success, negative on error. On error both buffers are
   * zero.
   */
  MLKEM_ESP32_MUST_CHECK
  static int generateKeypair(uint8_t *pk, uint8_t *sk) {
    return Binding<L>::keypair(pk, sk);
  }

  /*
   * Generate a key pair from a seed. The same seed always gives the same
   * key pair, so the seed is as secret as the secret key.
   *
   * pk:      output buffer of PUBLIC_KEY_SIZE bytes
   * sk:      output buffer of SECRET_KEY_SIZE bytes
   * seed:    input buffer of SEED_SIZE bytes
   * seedlen: length of seed; anything but SEED_SIZE is rejected
   *
   * Returns 0 on success, negative on error. On error both buffers are
   * zero.
   */
  MLKEM_ESP32_MUST_CHECK
  static int generateKeypairFromSeed(uint8_t *pk, uint8_t *sk,
                                     const uint8_t *seed, size_t seedlen) {
    return Binding<L>::keypairFromSeed(pk, sk, seed, seedlen);
  }

  /*
   * Make a shared secret, and the ciphertext that carries it to the owner
   * of a public key.
   *
   * ct:    output buffer of CIPHERTEXT_SIZE bytes; send it to the other side
   * ss:    output buffer of SHARED_SECRET_SIZE bytes; keep it
   * pk:    public key of the other side
   * pklen: length of pk; anything but PUBLIC_KEY_SIZE is rejected
   *
   * Returns 0 on success, negative on error: MLK_ERR_INVALID_PK if the key
   * is not a valid public key. On error both buffers are zero.
   */
  MLKEM_ESP32_MUST_CHECK
  static int encapsulate(uint8_t *ct, uint8_t *ss, const uint8_t *pk,
                         size_t pklen) {
    return Binding<L>::encapsulate(ct, ss, pk, pklen);
  }

  /*
   * Recover the shared secret from a ciphertext.
   *
   * ss:    output buffer of SHARED_SECRET_SIZE bytes
   * ct:    ciphertext received
   * ctlen: length of ct; anything but CIPHERTEXT_SIZE is rejected
   * sk:    secret key
   * sklen: length of sk; anything but SECRET_KEY_SIZE is rejected
   *
   * Returns 0 on success, negative on error: MLK_ERR_INVALID_SK if the
   * secret key is damaged. On error ss is zero.
   *
   * Returning 0 does not mean that the ciphertext was valid. For one that
   * was altered, or made for another key, the result is 0 and a shared
   * secret that differs from the sender's: confirm the secret by using it.
   */
  MLKEM_ESP32_MUST_CHECK
  static int decapsulate(uint8_t *ss, const uint8_t *ct, size_t ctlen,
                         const uint8_t *sk, size_t sklen) {
    return Binding<L>::decapsulate(ss, ct, ctlen, sk, sklen);
  }

  /*
   * Check a public key received from somewhere else. encapsulate() makes
   * the same check; use this to reject a key early.
   *
   * Returns 0 if the key is well formed, negative if not.
   */
  MLKEM_ESP32_MUST_CHECK
  static int checkPublicKey(const uint8_t *pk, size_t pklen) {
    return Binding<L>::checkPublicKey(pk, pklen);
  }

  /*
   * Check a secret key read from storage. decapsulate() makes the same
   * check. It detects a damaged key; it does not prove that the secret part
   * belongs to the public part.
   *
   * Returns 0 if the key is well formed, negative if not.
   */
  MLKEM_ESP32_MUST_CHECK
  static int checkSecretKey(const uint8_t *sk, size_t sklen) {
    return Binding<L>::checkSecretKey(sk, sklen);
  }

  /*
   * Check a secret key and copy out the public key it carries.
   *
   * pk:    output buffer of PUBLIC_KEY_SIZE bytes
   * sk:    secret key
   * sklen: length of sk; anything but SECRET_KEY_SIZE is rejected
   *
   * Returns 0 on success, negative if the secret key is not well formed;
   * pk is then zero.
   */
  MLKEM_ESP32_MUST_CHECK
  static int publicKeyFromSecretKey(uint8_t *pk, const uint8_t *sk,
                                    size_t sklen) {
    return Binding<L>::publicKeyFromSecretKey(pk, sk, sklen);
  }

  /*
   * Overwrite len bytes at ptr with zeros, in a way the compiler does not
   * remove. Use it to wipe a secret key, a seed or a shared secret after
   * use:
   *
   *   MLKEM768::secureZero(sk, sizeof(sk));
   */
  static void secureZero(void *ptr, size_t len) { mlkem::secureZero(ptr, len); }
};

#if __cplusplus < 201703L
/* Definitions, for code that takes the address of a constant. From C++17
 * on the declarations above are definitions already. */
template <unsigned L>
constexpr unsigned Variant<L>::PARAMETER_SET;
template <unsigned L>
constexpr size_t Variant<L>::PUBLIC_KEY_SIZE;
template <unsigned L>
constexpr size_t Variant<L>::SECRET_KEY_SIZE;
template <unsigned L>
constexpr size_t Variant<L>::CIPHERTEXT_SIZE;
template <unsigned L>
constexpr size_t Variant<L>::SHARED_SECRET_SIZE;
template <unsigned L>
constexpr size_t Variant<L>::SEED_SIZE;
#endif

} /* namespace mlkem */

#endif /* MLKEM_WRAPPER_H */
