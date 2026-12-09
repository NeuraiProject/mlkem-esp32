/*
 * Link check, C API: a program that uses only the parameter sets selected
 * with -DUSE_512, -DUSE_768 and -DUSE_1024 must link against the whole
 * library. It is linked, not run; run.sh then looks at which parameter sets
 * the linker kept.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stddef.h>
#include <stdint.h>

#include "mlkem_esp32.h"

static uint8_t pk[1568], sk[3168], ct[1568], ss[32];

#define USE(L)                                                               \
  static int use_##L(void)                                                   \
  {                                                                          \
    int ret = mlkem_esp32_##L##_keypair(pk, sk);                             \
    ret |= mlkem_esp32_##L##_encapsulate(ct, ss, pk,                         \
                                         MLKEM##L##_PUBLICKEYBYTES);         \
    ret |= mlkem_esp32_##L##_decapsulate(ss, ct, MLKEM##L##_CIPHERTEXTBYTES, \
                                         sk, MLKEM##L##_SECRETKEYBYTES);     \
    return ret;                                                              \
  }

#ifdef USE_512
USE(512)
#endif
#ifdef USE_768
USE(768)
#endif
#ifdef USE_1024
USE(1024)
#endif

int main(void)
{
  int ret = 0;
#ifdef USE_512
  ret |= use_512();
#endif
#ifdef USE_768
  ret |= use_768();
#endif
#ifdef USE_1024
  ret |= use_1024();
#endif
  return ret;
}
