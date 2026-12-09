/*
 * Link check, C++ classes: a program that uses only the parameter sets
 * selected with -DUSE_512, -DUSE_768 and -DUSE_1024 must link against the
 * whole library. It is linked, not run; run.sh then looks at which
 * parameter sets the linker kept.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <cstddef>
#include <cstdint>

#ifdef USE_512
#include "MLKEM512.h"
#endif
#ifdef USE_768
#include "MLKEM768.h"
#endif
#ifdef USE_1024
#include "MLKEM1024.h"
#endif

static uint8_t pk[1568], sk[3168], ct[1568], ss[32];

template <typename Variant> static int use() {
  int ret = Variant::generateKeypair(pk, sk);
  ret |= Variant::encapsulate(ct, ss, pk, Variant::PUBLIC_KEY_SIZE);
  ret |= Variant::decapsulate(ss, ct, Variant::CIPHERTEXT_SIZE, sk,
                              Variant::SECRET_KEY_SIZE);
  return ret;
}

int main() {
  int ret = 0;
#ifdef USE_512
  ret |= use<MLKEM512>();
#endif
#ifdef USE_768
  ret |= use<MLKEM768>();
#endif
#ifdef USE_1024
  ret |= use<MLKEM1024>();
#endif
  return ret;
}
