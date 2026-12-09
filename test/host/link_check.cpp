/*
 * Link check, C++ classes: a program that uses only the parameter sets
 * selected with -DUSE_512, -DUSE_768 and -DUSE_1024 must link against the
 * whole library. It is linked, not run; run.sh then looks at which
 * parameter sets the linker kept.
 *
 * With -DUSE_NVS the program uses the NVS classes of those parameter sets
 * instead, every function of them.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <cstddef>
#include <cstdint>

#ifdef USE_NVS
#ifdef USE_512
#include "MLKEM512_NVS.h"
#endif
#ifdef USE_768
#include "MLKEM768_NVS.h"
#endif
#ifdef USE_1024
#include "MLKEM1024_NVS.h"
#endif
#else
#ifdef USE_512
#include "MLKEM512.h"
#endif
#ifdef USE_768
#include "MLKEM768.h"
#endif
#ifdef USE_1024
#include "MLKEM1024.h"
#endif
#endif /* !USE_NVS */

static uint8_t pk[1568], sk[3168], ct[1568], ss[32];

#ifdef USE_NVS

template <typename Store> static int use() {
  typedef typename Store::Key Variant;
  bool ok = Store::generateAndSave("ns", pk, sk);
  ok = Store::saveSeed("ns", ct, Variant::SEED_SIZE) && ok;
  ok = Store::saveKeypair("ns", pk, Variant::PUBLIC_KEY_SIZE, sk,
                          Variant::SECRET_KEY_SIZE) &&
       ok;
  ok = Store::loadKeypair("ns", pk, sk) && ok;
  ok = Store::loadPublicKey("ns", pk) && ok;
  ok = Store::hasKeypair("ns") && ok;
  ok = Store::eraseKeypair("ns") && ok;
  return ok ? 0 : 1;
}

int main() {
  int ret = ss[0];
#ifdef USE_512
  ret |= use<MLKEM512_NVS>();
#endif
#ifdef USE_768
  ret |= use<MLKEM768_NVS>();
#endif
#ifdef USE_1024
  ret |= use<MLKEM1024_NVS>();
#endif
  return ret;
}

#else /* USE_NVS */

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

#endif /* !USE_NVS */
