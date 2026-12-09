/*
 * Host smoke test: ML-KEM-512, 768 and 1024 through the C API of the port.
 *
 * The same round trip as smoke.cpp, from a C program: it also shows that
 * mlkem_esp32.h is usable from strict C99.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <string.h>

#include "mlkem_esp32.h"

static int failures = 0;

static void check(int ok, const char *variant, const char *what)
{
  printf("  [%s] %s: %s\n", ok ? "PASS" : "FAIL", variant, what);
  if (!ok)
  {
    failures++;
  }
}

#define ROUND_TRIP(L)                                                         \
  static void round_trip_##L(void)                                            \
  {                                                                           \
    const char *name = "ML-KEM-" #L;                                          \
    uint8_t pk[MLKEM##L##_PUBLICKEYBYTES], pk2[MLKEM##L##_PUBLICKEYBYTES];    \
    uint8_t sk[MLKEM##L##_SECRETKEYBYTES], sk2[MLKEM##L##_SECRETKEYBYTES];    \
    uint8_t ct[MLKEM##L##_CIPHERTEXTBYTES];                                   \
    uint8_t ss_sender[MLKEM_BYTES], ss_receiver[MLKEM_BYTES];                 \
    uint8_t seed[MLKEM_ESP32_SEEDBYTES];                                      \
    size_t i;                                                                 \
                                                                              \
    check(mlkem_esp32_##L##_keypair(pk, sk) == 0, name, "keygen");            \
    check(mlkem_esp32_##L##_check_public_key(pk, sizeof(pk)) == 0, name,      \
          "public key passes its check");                                     \
    check(mlkem_esp32_##L##_check_secret_key(sk, sizeof(sk)) == 0, name,      \
          "secret key passes its check");                                     \
    check(mlkem_esp32_##L##_public_key_from_secret_key(pk2, sk,               \
                                                       sizeof(sk)) == 0 &&    \
              memcmp(pk2, pk, sizeof(pk)) == 0,                               \
          name, "public key recovered from the secret key");                  \
                                                                              \
    check(mlkem_esp32_##L##_encapsulate(ct, ss_sender, pk, sizeof(pk)) == 0,  \
          name, "encapsulate");                                               \
    check(mlkem_esp32_##L##_decapsulate(ss_receiver, ct, sizeof(ct), sk,      \
                                        sizeof(sk)) == 0 &&                   \
              memcmp(ss_receiver, ss_sender, sizeof(ss_sender)) == 0,         \
          name, "decapsulate gives the sender's secret");                     \
                                                                              \
    ct[sizeof(ct) / 2] ^= 0x01;                                               \
    check(mlkem_esp32_##L##_decapsulate(ss_receiver, ct, sizeof(ct), sk,      \
                                        sizeof(sk)) == 0 &&                   \
              memcmp(ss_receiver, ss_sender, sizeof(ss_sender)) != 0,         \
          name, "a tampered ciphertext gives 0 and another secret");          \
                                                                              \
    check(mlkem_esp32_##L##_decapsulate(ss_receiver, ct, sizeof(ct) - 1, sk,  \
                                        sizeof(sk)) ==                        \
              MLKEM_ESP32_ERR_INVALID_LENGTH,                                 \
          name, "a short ciphertext is rejected");                            \
                                                                              \
    for (i = 0; i < sizeof(seed); i++)                                        \
    {                                                                         \
      seed[i] = (uint8_t)i;                                                   \
    }                                                                         \
    check(mlkem_esp32_##L##_keypair_from_seed(pk, sk, seed, sizeof(seed)) ==  \
                  0 &&                                                        \
              mlkem_esp32_##L##_keypair_from_seed(pk2, sk2, seed,             \
                                                  sizeof(seed)) == 0 &&       \
              memcmp(pk2, pk, sizeof(pk)) == 0 &&                             \
              memcmp(sk2, sk, sizeof(sk)) == 0,                               \
          name, "the same seed gives the same key pair");                     \
                                                                              \
    mlkem_esp32_secure_zero(sk, sizeof(sk));                                  \
    mlkem_esp32_secure_zero(sk2, sizeof(sk2));                                \
    check(memcmp(sk, sk2, sizeof(sk)) == 0 && sk[0] == 0 &&                   \
              sk[sizeof(sk) - 1] == 0,                                        \
          name, "secure_zero");                                               \
  }

ROUND_TRIP(512)
ROUND_TRIP(768)
ROUND_TRIP(1024)

int main(void)
{
  round_trip_512();
  round_trip_768();
  round_trip_1024();
  printf("%s\n", failures == 0 ? "ALL PASSED" : "FAILED");
  return failures == 0 ? 0 : 1;
}
