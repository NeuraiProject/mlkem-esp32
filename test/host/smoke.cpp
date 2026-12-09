/*
 * Host smoke test: ML-KEM-512, 768 and 1024 through the Arduino wrapper
 * classes.
 *
 * For each parameter set: generate a key pair, check both keys, recover the
 * public key from the secret key, encapsulate, decapsulate, and see that
 * both sides hold the same secret. Then the things that must differ: two
 * encapsulations for one key, a tampered ciphertext, another key pair. It
 * is a link and sanity check, not a conformance test.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <cstdio>
#include <cstring>
#include <vector>

#include "MLKEM1024.h"
#include "MLKEM512.h"
#include "MLKEM768.h"

static int failures = 0;

static void check(bool ok, const char *variant, const char *what) {
  std::printf("  [%s] %s: %s\n", ok ? "PASS" : "FAIL", variant, what);
  if (!ok) {
    failures++;
  }
}

template <typename Variant>
static void roundTrip(const char *name, size_t pkSize, size_t skSize,
                      size_t ctSize) {
  typedef std::vector<uint8_t> Bytes;
  Bytes pk(Variant::PUBLIC_KEY_SIZE), sk(Variant::SECRET_KEY_SIZE);
  Bytes pk2(Variant::PUBLIC_KEY_SIZE), sk2(Variant::SECRET_KEY_SIZE);
  Bytes ct(Variant::CIPHERTEXT_SIZE), ct2(Variant::CIPHERTEXT_SIZE);
  Bytes ssSender(Variant::SHARED_SECRET_SIZE);
  Bytes ssReceiver(Variant::SHARED_SECRET_SIZE);
  Bytes ss2(Variant::SHARED_SECRET_SIZE);
  Bytes seed(Variant::SEED_SIZE);

  check(pk.size() == pkSize && sk.size() == skSize && ct.size() == ctSize &&
            ssSender.size() == 32 && seed.size() == 64,
        name, "sizes of FIPS 203");

  check(Variant::generateKeypair(pk.data(), sk.data()) == 0, name, "keygen");
  check(Variant::checkPublicKey(pk.data(), pk.size()) == 0, name,
        "public key passes its check");
  check(Variant::checkSecretKey(sk.data(), sk.size()) == 0, name,
        "secret key passes its check");
  check(Variant::publicKeyFromSecretKey(pk2.data(), sk.data(), sk.size()) ==
                0 &&
            pk2 == pk,
        name, "public key recovered from the secret key");

  check(Variant::encapsulate(ct.data(), ssSender.data(), pk.data(),
                             pk.size()) == 0,
        name, "encapsulate");
  check(Variant::decapsulate(ssReceiver.data(), ct.data(), ct.size(),
                             sk.data(), sk.size()) == 0 &&
            ssReceiver == ssSender,
        name, "decapsulate gives the sender's secret");

  check(Variant::encapsulate(ct2.data(), ss2.data(), pk.data(), pk.size()) ==
                0 &&
            ct2 != ct && ss2 != ssSender,
        name, "a second encapsulation gives another ciphertext and secret");

  ct[ct.size() / 2] ^= 0x01;
  check(Variant::decapsulate(ss2.data(), ct.data(), ct.size(), sk.data(),
                             sk.size()) == 0 &&
            ss2 != ssSender,
        name, "a tampered ciphertext gives 0 and another secret");
  ct[ct.size() / 2] ^= 0x01;

  check(Variant::generateKeypair(pk2.data(), sk2.data()) == 0 && pk2 != pk &&
            sk2 != sk,
        name, "a second keygen gives another key pair");
  check(Variant::decapsulate(ss2.data(), ct.data(), ct.size(), sk2.data(),
                             sk2.size()) == 0 &&
            ss2 != ssSender,
        name, "another secret key gives 0 and another secret");

  for (size_t i = 0; i < seed.size(); i++) {
    seed[i] = static_cast<uint8_t>(i);
  }
  check(Variant::generateKeypairFromSeed(pk.data(), sk.data(), seed.data(),
                                         seed.size()) == 0 &&
            Variant::generateKeypairFromSeed(pk2.data(), sk2.data(),
                                             seed.data(), seed.size()) == 0 &&
            pk2 == pk && sk2 == sk,
        name, "the same seed gives the same key pair");
  seed[0] ^= 0x01;
  check(Variant::generateKeypairFromSeed(pk2.data(), sk2.data(), seed.data(),
                                         seed.size()) == 0 &&
            pk2 != pk && sk2 != sk,
        name, "another seed gives another key pair");

  Variant::secureZero(sk.data(), sk.size());
  check(sk == Bytes(sk.size(), 0), name, "secureZero");
}

int main() {
  roundTrip<MLKEM512>("ML-KEM-512", 800, 1632, 768);
  roundTrip<MLKEM768>("ML-KEM-768", 1184, 2400, 1088);
  roundTrip<MLKEM1024>("ML-KEM-1024", 1568, 3168, 1568);
  std::printf("%s\n", failures == 0 ? "ALL PASSED" : "FAILED");
  return failures == 0 ? 0 : 1;
}
