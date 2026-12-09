/*
 * API contract test: what mlkem_esp32.h promises on top of mlkem-native,
 * checked through both interfaces (the C API of the port and the C++
 * classes) for ML-KEM-512, 768 and 1024.
 *
 *   lengths    every input with one byte less, one byte more and no bytes
 *              gives MLKEM_ESP32_ERR_INVALID_LENGTH, and during that call
 *              neither the allocator nor a random source is called: the
 *              core was not entered
 *   wiping     the outputs are filled with 0xA5 before every call that must
 *              fail and must be all zero after it. The failures: a wrong
 *              length, each call to the random source failing in turn, each
 *              allocation failing in turn, a public key that is not valid,
 *              a secret key that is not valid
 *   rejection  a ciphertext of the right length with one bit changed gives
 *              0 and a secret that differs from the sender's, the same one
 *              every time
 *
 * It also pins down what later tests rely on: key generation asks the
 * random source for 64 bytes in one call, encapsulation for 32 bytes in one
 * call, and nothing else asks for randomness.
 *
 * Every buffer is a heap block of exactly the length passed, so that
 * AddressSanitizer sees any access beyond it.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <cstdio>
#include <cstring>
#include <string>

#include "alloc_host.h"
#include "port_api.h"
#include "rng_host.h"

/****************************** Test doubles *******************************/

/* The registered random source of this test: real random bytes, counted,
 * with one call that can be made to fail. */
struct Source {
  int calls;
  size_t bytes;
  int failOn; /* this call fails (1 = the next one); 0 = never */
};
static Source source;

static int testSource(uint8_t *out, size_t outlen, void *context) {
  Source *s = static_cast<Source *>(context);
  s->calls++;
  s->bytes += outlen;
  if (s->failOn != 0 && s->calls == s->failOn) {
    /* A source that fails after writing: the library must not use it. */
    std::memset(out, 0x5A, outlen);
    return -1;
  }
  return mlkem_esp32_default_rng(out, outlen, nullptr);
}

/* Start counting again, with the given allocation and the given call to the
 * random source failing; 0 for none. */
static void arm(int failAlloc = 0, int failSource = 0) {
  source.calls = 0;
  source.bytes = 0;
  source.failOn = failSource;
  rng_host_reset();
  alloc_host_reset(failAlloc);
}

/* Since arm(): no allocation and no randomness were asked for. */
static bool coreNotEntered() {
  return alloc_host_calls() == 0 && source.calls == 0 && rng_host_calls() == 0;
}

/********************************* Tests ***********************************/

/* The material itself, and the operations with valid inputs. */
static Material validMaterial(const Api &api) {
  Material m;
  arm();
  Call keys = invoke(api, KEYPAIR);
  expect(keys.ret == 0, "keypair");
  expect(source.calls == 1 && source.bytes == 2 * MLKEM_SYMBYTES,
         "keypair asks the random source for 64 bytes in one call");
  m.pk = keys.out1;
  m.sk = keys.out2;

  arm();
  Call enc = invoke(api, ENCAPSULATE, m.pk);
  expect(enc.ret == 0, "encapsulate");
  expect(source.calls == 1 && source.bytes == MLKEM_SYMBYTES,
         "encapsulate asks the random source for 32 bytes in one call");
  m.ct = enc.out1;
  m.ss = enc.out2;

  m.seed = Buf(api.seedBytes, 0);
  expect(mlkem_esp32_default_rng(m.seed.data(), m.seed.size(), nullptr) == 0,
         "seed");

  arm();
  Call dec = invoke(api, DECAPSULATE, m.ct, m.sk);
  expect(dec.ret == 0 && dec.out1 == m.ss,
         "decapsulate gives the sender's secret");
  expect(invoke(api, CHECK_PUBLIC_KEY, m.pk).ret == 0, "check public key");
  expect(invoke(api, CHECK_SECRET_KEY, m.sk).ret == 0, "check secret key");
  Call pub = invoke(api, PUBLIC_KEY_FROM_SECRET_KEY, m.sk);
  expect(pub.ret == 0 && pub.out1 == m.pk,
         "public key from secret key gives the public key");
  Call derand = invoke(api, KEYPAIR_FROM_SEED, m.seed);
  expect(derand.ret == 0 && !derand.wiped(), "keypair from seed");
  expect(source.calls == 0 && rng_host_calls() == 0,
         "only keypair and encapsulate ask for randomness");
  expect(alloc_host_outstanding() == 0, "no working memory left allocated");
  return m;
}

/* One call with wrong lengths. */
static void wrongLength(const Api &api, Kind kind, const Buf &in1,
                        const Buf &in2, const std::string &what) {
  arm();
  Call call = invoke(api, kind, in1, in2);
  expect(call.ret == MLKEM_ESP32_ERR_INVALID_LENGTH,
         what + ": returns MLKEM_ESP32_ERR_INVALID_LENGTH");
  expect(coreNotEntered(), what + ": no allocation and no randomness");
  expect(call.wiped(), what + ": outputs are zero");
}

static void lengths(const Api &api, const Material &m) {
  for (int k = 0; k < KINDS; k++) {
    Kind kind = static_cast<Kind>(k);
    Buf in1, in2;
    inputsOf(kind, m, &in1, &in2);
    if (in1.size() == 0) {
      continue; /* keypair has no input */
    }
    const size_t wrong1[] = {in1.size() - 1, in1.size() + 1, 0};
    for (size_t i = 0; i < 3; i++) {
      wrongLength(api, kind, in1.resized(wrong1[i]), in2,
                  describe(kindName(kind), "first input of length",
                           static_cast<long>(wrong1[i])));
    }
    if (in2.size() == 0) {
      continue;
    }
    const size_t wrong2[] = {in2.size() - 1, in2.size() + 1, 0};
    for (size_t i = 0; i < 3; i++) {
      wrongLength(api, kind, in1, in2.resized(wrong2[i]),
                  describe(kindName(kind), "second input of length",
                           static_cast<long>(wrong2[i])));
      wrongLength(api, kind, in1.resized(wrong1[i]), in2.resized(wrong2[i]),
                  describe(kindName(kind), "both inputs wrong, case",
                           static_cast<long>(i)));
    }
  }
}

/* Each allocation and each call to the random source failing in turn. */
static void failuresInTurn(const Api &api, const Material &m) {
  for (int k = 0; k < KINDS; k++) {
    Kind kind = static_cast<Kind>(k);
    Buf in1, in2;
    inputsOf(kind, m, &in1, &in2);

    int tested = 0;
    for (int n = 1; n <= 1000; n++) {
      arm(n, 0);
      Call call = invoke(api, kind, in1, in2);
      if (alloc_host_calls() < n) {
        /* The operation needs fewer than n allocations: none failed. */
        expect(call.ret == 0,
               describe(kindName(kind), "succeeds below allocation", n));
        break;
      }
      tested++;
      expect(call.ret == MLK_ERR_OUT_OF_MEMORY,
             describe(kindName(kind),
                      "returns MLK_ERR_OUT_OF_MEMORY, failed allocation", n));
      expect(call.wiped(),
             describe(kindName(kind),
                      "outputs are zero, failed allocation", n));
      expect(alloc_host_outstanding() == 0,
             describe(kindName(kind),
                      "frees its working memory, failed allocation", n));
    }
#if defined(MLKEM_ESP32_USE_STACK)
    expect(tested == 0, std::string(kindName(kind)) +
                            ": the stack build calls no allocator");
#else
    expect(tested > 0 && tested < 1000,
           std::string(kindName(kind)) + ": at least one allocation failed");
#endif

    tested = 0;
    for (int n = 1; n <= 1000; n++) {
      arm(0, n);
      Call call = invoke(api, kind, in1, in2);
      if (source.calls < n) {
        expect(call.ret == 0,
               describe(kindName(kind), "succeeds below random call", n));
        break;
      }
      tested++;
      expect(call.ret == MLK_ERR_RNG_FAIL,
             describe(kindName(kind),
                      "returns MLK_ERR_RNG_FAIL, failed random call", n));
      expect(call.wiped(),
             describe(kindName(kind),
                      "outputs are zero, failed random call", n));
      expect(alloc_host_outstanding() == 0,
             describe(kindName(kind),
                      "frees its working memory, failed random call", n));
    }
    expect(tested == ((kind == KEYPAIR || kind == ENCAPSULATE) ? 1 : 0),
           std::string(kindName(kind)) +
               ": every call to the random source was made to fail");
  }
}

/* Keys of the right length that are not valid. */
static void invalidKeys(const Api &api, const Material &m) {
  /* The first coefficient set to 4095, above q - 1 = 3328: FIPS 203,
   * section 7.2, modulus check. */
  Buf badPk = m.pk;
  badPk[0] = 0xFF;
  badPk[1] |= 0x0F;
  arm();
  expect(invoke(api, CHECK_PUBLIC_KEY, badPk).ret == MLK_ERR_INVALID_PK,
         "check public key: a coefficient out of range is rejected");
  Call enc = invoke(api, ENCAPSULATE, badPk);
  expect(enc.ret == MLK_ERR_INVALID_PK,
         "encapsulate: invalid public key returns MLK_ERR_INVALID_PK");
  expect(enc.wiped(), "encapsulate: invalid public key, outputs are zero");

  /* A secret key is dk_pke || ek || H(ek) || z. One bit changed in H(ek),
   * then one in ek: FIPS 203, section 7.3, hash check. */
  const size_t positions[] = {api.skBytes - 2 * MLKEM_SYMBYTES,
                              api.skBytes - 2 * MLKEM_SYMBYTES - api.pkBytes};
  const char *const where[] = {"hash", "embedded public key"};
  for (size_t i = 0; i < 2; i++) {
    Buf badSk = m.sk;
    badSk[positions[i]] ^= 0x01;
    std::string what = std::string("damaged ") + where[i];
    expect(invoke(api, CHECK_SECRET_KEY, badSk).ret == MLK_ERR_INVALID_SK,
           "check secret key: " + what + " is rejected");
    Call dec = invoke(api, DECAPSULATE, m.ct, badSk);
    expect(dec.ret == MLK_ERR_INVALID_SK,
           "decapsulate: " + what + " returns MLK_ERR_INVALID_SK");
    expect(dec.wiped(), "decapsulate: " + what + ", output is zero");
    Call pub = invoke(api, PUBLIC_KEY_FROM_SECRET_KEY, badSk);
    expect(pub.ret == MLK_ERR_INVALID_SK,
           "public key from secret key: " + what +
               " returns MLK_ERR_INVALID_SK");
    expect(pub.wiped(),
           "public key from secret key: " + what + ", output is zero");
  }
  expect(alloc_host_outstanding() == 0, "no working memory left allocated");
}

/* A ciphertext of the right length is never an error. */
static void implicitRejection(const Api &api, const Material &m) {
  const size_t positions[] = {0, api.ctBytes / 2, api.ctBytes - 1};
  for (size_t i = 0; i < 3; i++) {
    Buf ct = m.ct;
    ct[positions[i]] ^= 0x80;
    std::string what =
        describe("decapsulate", "ciphertext with a bit changed in byte",
                 static_cast<long>(positions[i]));
    Call first = invoke(api, DECAPSULATE, ct, m.sk);
    Call second = invoke(api, DECAPSULATE, ct, m.sk);
    expect(first.ret == 0 && second.ret == 0, what + ": returns 0");
    expect(first.out1 != m.ss, what + ": another secret");
    expect(!first.out1.allZero(), what + ": the secret is not zero");
    expect(first.out1 == second.out1, what + ": the same secret every time");
  }
}

/* The cases of the review, with their literal sizes: ML-KEM-768 only. */
static void literalCases768(const Api &api, const Material &m) {
  const size_t badCt[] = {1087, 1089};
  const size_t badSk[] = {2399, 2401};
  for (size_t i = 0; i < 2; i++) {
    wrongLength(api, DECAPSULATE, m.ct.resized(badCt[i]), m.sk,
                describe("decapsulate", "ciphertext of",
                         static_cast<long>(badCt[i])));
    wrongLength(api, DECAPSULATE, m.ct, m.sk.resized(badSk[i]),
                describe("decapsulate", "secret key of",
                         static_cast<long>(badSk[i])));
  }
  Buf ct = m.ct;
  expect(ct.size() == 1088, "a ciphertext of ML-KEM-768 has 1088 bytes");
  ct[0] ^= 0x01;
  Call first = invoke(api, DECAPSULATE, ct, m.sk);
  Call second = invoke(api, DECAPSULATE, ct, m.sk);
  expect(first.ret == 0 && first.out1 != m.ss && second.ret == 0 &&
             second.out1 == first.out1,
         "decapsulate: 1088 bytes with one bit changed give 0 and another "
         "secret, twice the same");
}

static void contract(const Api &api) {
  tally().current = api.name;
  int before = tally().checks, failedBefore = tally().failures;

  mlkem_esp32_set_rng(testSource, &source);
  Material m = validMaterial(api);
  lengths(api, m);
  failuresInTurn(api, m);
  invalidKeys(api, m);
  implicitRejection(api, m);
  if (api.ctBytes == 1088) {
    literalCases768(api, m);
  }

  /* The lengths again with the default source: it is not reached either. */
  mlkem_esp32_set_rng(nullptr, nullptr);
  lengths(api, m);

  std::printf("  [%s] %s: %d checks\n",
              tally().failures == failedBefore ? "PASS" : "FAIL", api.name,
              tally().checks - before);
}

/* Both interfaces give the same bytes for the same seed. */
static void sameResult(const Api &a, const Api &b) {
  tally().current = a.name;
  Buf seed(a.seedBytes, 0);
  for (size_t i = 0; i < seed.size(); i++) {
    seed[i] = static_cast<uint8_t>(0xC0 + i);
  }
  Call fromA = invoke(a, KEYPAIR_FROM_SEED, seed);
  Call fromB = invoke(b, KEYPAIR_FROM_SEED, seed);
  expect(fromA.ret == 0 && fromB.ret == 0 && fromA.out1 == fromB.out1 &&
             fromA.out2 == fromB.out2,
         std::string("same key pair from a seed as ") + b.name);
}

int main() {
  const Api *apis = allApis();
  for (size_t i = 0; i < APIS; i++) {
    contract(apis[i]);
  }
  for (size_t i = 0; i < LEVELS; i++) {
    sameResult(apis[i], apis[i + LEVELS]);
  }
#if defined(MLKEM_ESP32_USE_STACK)
  std::printf("  [note] stack build: no allocation can be made to fail\n");
#endif
  return verdict();
}
