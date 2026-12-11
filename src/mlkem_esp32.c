/*
 * mlkem_esp32.c - the C API of the ESP32 port: lengths, wiping on error,
 * random source dispatch and secure wiping
 *
 * Platform independent: the part that talks to the ESP32 is in src/esp32/.
 *
 * The cryptography is mlkem-native's and is reached only through its public
 * API (mlkem_native.h). What this file adds is described in mlkem_esp32.h:
 * the length of every input is checked before the core is entered, and
 * every output is zero when a function returns an error.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>

#include "mlkem-native/common.h" /* the core's configuration, needed by verify.h */
#include "mlkem-native/verify.h" /* mlk_zeroize() */

#include "mlkem_esp32.h"

/****************************** Random source ******************************/

static mlkem_esp32_rng_t registered_rng;
static void *registered_context;

void mlkem_esp32_set_rng(mlkem_esp32_rng_t rng, void *context)
{
  registered_rng = rng;
  registered_context = rng != NULL ? context : NULL;
}

int mlkem_esp32_randombytes(uint8_t *out, size_t outlen)
{
  mlkem_esp32_rng_t rng = registered_rng;
  void *context = registered_context;

  if (outlen == 0)
  {
    return 0;
  }
  if (out == NULL)
  {
    return -1;
  }
  if (rng == NULL)
  {
    rng = mlkem_esp32_default_rng;
    context = NULL;
  }
  if (rng(out, outlen, context) != 0)
  {
    /* Whatever a failed source left behind must not be used. */
    mlk_zeroize(out, outlen);
    return -1;
  }
  return 0;
}

/****************************** Secure wiping ******************************/

void mlkem_esp32_secure_zero(void *ptr, size_t len)
{
  if (ptr != NULL && len != 0)
  {
    mlk_zeroize(ptr, len);
  }
}

/******************************* Operations ********************************/

/*
 * The second rule of mlkem_esp32.h, in one place: every function with
 * outputs returns through wipe_on_error(), so that an error leaves all of
 * them zero. mlkem-native itself leaves an output either untouched or zero
 * (API-CONVENTIONS.md, "Output buffers on error"); untouched would be
 * whatever the caller had there.
 *
 * out2 is NULL for the functions with one output.
 */
static int wipe_on_error(int ret, uint8_t *out1, size_t len1, uint8_t *out2,
                         size_t len2)
{
  if (ret != 0)
  {
    mlk_zeroize(out1, len1);
    if (out2 != NULL)
    {
      mlk_zeroize(out2, len2);
    }
  }
  return ret;
}

/*
 * A secret key is dk_pke || ek || H(ek) || z (FIPS 203, Algorithm 16), with
 * H(ek) and z of MLKEM_SYMBYTES bytes each: this is where ek, the public
 * key, starts.
 */
#define PK_OFFSET_IN_SK(L) \
  (MLKEM##L##_SECRETKEYBYTES - MLKEM##L##_PUBLICKEYBYTES - 2 * MLKEM_SYMBYTES)

/*
 * The seven operations of parameter set L. One function per level and
 * operation, each calling only what it needs, so that the linker drops the
 * levels and operations a program does not use.
 *
 * The first rule of mlkem_esp32.h is the first thing each function does:
 * with a wrong length, mlkem-native is not called.
 */
#define MLKEM_ESP32_LEVEL(L)                                                  \
  int mlkem_esp32_##L##_keypair(uint8_t *pk, uint8_t *sk)                     \
  {                                                                           \
    return wipe_on_error(PQCP_MLKEM_NATIVE_MLKEM##L##_keypair(pk, sk), pk,    \
                         MLKEM##L##_PUBLICKEYBYTES, sk,                       \
                         MLKEM##L##_SECRETKEYBYTES);                          \
  }                                                                           \
                                                                              \
  int mlkem_esp32_##L##_keypair_from_seed(uint8_t *pk, uint8_t *sk,           \
                                          const uint8_t *seed,                \
                                          size_t seedlen)                     \
  {                                                                           \
    int ret = MLKEM_ESP32_ERR_INVALID_LENGTH;                                 \
    if (seedlen == MLKEM_ESP32_SEEDBYTES)                                     \
    {                                                                         \
      ret = PQCP_MLKEM_NATIVE_MLKEM##L##_keypair_derand(pk, sk, seed);        \
    }                                                                         \
    return wipe_on_error(ret, pk, MLKEM##L##_PUBLICKEYBYTES, sk,              \
                         MLKEM##L##_SECRETKEYBYTES);                          \
  }                                                                           \
                                                                              \
  int mlkem_esp32_##L##_encapsulate(uint8_t *ct, uint8_t *ss,                 \
                                    const uint8_t *pk, size_t pklen)          \
  {                                                                           \
    int ret = MLKEM_ESP32_ERR_INVALID_LENGTH;                                 \
    if (pklen == MLKEM##L##_PUBLICKEYBYTES)                                   \
    {                                                                         \
      ret = PQCP_MLKEM_NATIVE_MLKEM##L##_enc(ct, ss, pk);                     \
    }                                                                         \
    return wipe_on_error(ret, ct, MLKEM##L##_CIPHERTEXTBYTES, ss,             \
                         MLKEM_BYTES);                                        \
  }                                                                           \
                                                                              \
  int mlkem_esp32_##L##_decapsulate(uint8_t *ss, const uint8_t *ct,           \
                                    size_t ctlen, const uint8_t *sk,          \
                                    size_t sklen)                             \
  {                                                                           \
    int ret = MLKEM_ESP32_ERR_INVALID_LENGTH;                                 \
    if (ctlen == MLKEM##L##_CIPHERTEXTBYTES &&                                \
        sklen == MLKEM##L##_SECRETKEYBYTES)                                   \
    {                                                                         \
      ret = PQCP_MLKEM_NATIVE_MLKEM##L##_dec(ss, ct, sk);                     \
    }                                                                         \
    return wipe_on_error(ret, ss, MLKEM_BYTES, NULL, 0);                      \
  }                                                                           \
                                                                              \
  int mlkem_esp32_##L##_check_public_key(const uint8_t *pk, size_t pklen)     \
  {                                                                           \
    if (pklen != MLKEM##L##_PUBLICKEYBYTES)                                   \
    {                                                                         \
      return MLKEM_ESP32_ERR_INVALID_LENGTH;                                  \
    }                                                                         \
    return PQCP_MLKEM_NATIVE_MLKEM##L##_check_pk(pk);                         \
  }                                                                           \
                                                                              \
  int mlkem_esp32_##L##_check_secret_key(const uint8_t *sk, size_t sklen)     \
  {                                                                           \
    if (sklen != MLKEM##L##_SECRETKEYBYTES)                                   \
    {                                                                         \
      return MLKEM_ESP32_ERR_INVALID_LENGTH;                                  \
    }                                                                         \
    return PQCP_MLKEM_NATIVE_MLKEM##L##_check_sk(sk);                         \
  }                                                                           \
                                                                              \
  int mlkem_esp32_##L##_public_key_from_secret_key(uint8_t *pk,               \
                                                   const uint8_t *sk,         \
                                                   size_t sklen)              \
  {                                                                           \
    int ret = MLKEM_ESP32_ERR_INVALID_LENGTH;                                 \
    if (sklen == MLKEM##L##_SECRETKEYBYTES)                                   \
    {                                                                         \
      ret = PQCP_MLKEM_NATIVE_MLKEM##L##_check_sk(sk);                        \
      if (ret == 0)                                                           \
      {                                                                       \
        memcpy(pk, sk + PK_OFFSET_IN_SK(L), MLKEM##L##_PUBLICKEYBYTES);       \
      }                                                                       \
    }                                                                         \
    return wipe_on_error(ret, pk, MLKEM##L##_PUBLICKEYBYTES, NULL, 0);        \
  }

MLKEM_ESP32_LEVEL(512)
MLKEM_ESP32_LEVEL(768)
MLKEM_ESP32_LEVEL(1024)
