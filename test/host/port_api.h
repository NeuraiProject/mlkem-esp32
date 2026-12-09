/*
 * What the host tests of the port share: the two interfaces of the library
 * as one table, exact-size buffers, the calls with their outputs, and the
 * count of checks.
 *
 * Everything is inline, so that a test can use a part of it without
 * warnings about the rest.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef PORT_API_H
#define PORT_API_H

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "MLKEM1024.h"
#include "MLKEM512.h"
#include "MLKEM768.h"

/******************************* Interfaces ********************************/

/* One parameter set through one of the two interfaces. */
struct Api {
  const char *name;
  size_t pkBytes, skBytes, ctBytes, ssBytes, seedBytes;
  int (*keypair)(uint8_t *pk, uint8_t *sk);
  int (*keypairFromSeed)(uint8_t *pk, uint8_t *sk, const uint8_t *seed,
                         size_t seedlen);
  int (*encapsulate)(uint8_t *ct, uint8_t *ss, const uint8_t *pk,
                     size_t pklen);
  int (*decapsulate)(uint8_t *ss, const uint8_t *ct, size_t ctlen,
                     const uint8_t *sk, size_t sklen);
  int (*checkPublicKey)(const uint8_t *pk, size_t pklen);
  int (*checkSecretKey)(const uint8_t *sk, size_t sklen);
  int (*publicKeyFromSecretKey)(uint8_t *pk, const uint8_t *sk, size_t sklen);
};

template <typename Variant> inline Api classApi(const char *name) {
  Api api = {name,
             Variant::PUBLIC_KEY_SIZE,
             Variant::SECRET_KEY_SIZE,
             Variant::CIPHERTEXT_SIZE,
             Variant::SHARED_SECRET_SIZE,
             Variant::SEED_SIZE,
             &Variant::generateKeypair,
             &Variant::generateKeypairFromSeed,
             &Variant::encapsulate,
             &Variant::decapsulate,
             &Variant::checkPublicKey,
             &Variant::checkSecretKey,
             &Variant::publicKeyFromSecretKey};
  return api;
}

#define C_API(L)                                                             \
  {                                                                          \
    "C API, ML-KEM-" #L, MLKEM##L##_PUBLICKEYBYTES,                          \
        MLKEM##L##_SECRETKEYBYTES, MLKEM##L##_CIPHERTEXTBYTES, MLKEM_BYTES,  \
        MLKEM_ESP32_SEEDBYTES, mlkem_esp32_##L##_keypair,                    \
        mlkem_esp32_##L##_keypair_from_seed, mlkem_esp32_##L##_encapsulate,  \
        mlkem_esp32_##L##_decapsulate, mlkem_esp32_##L##_check_public_key,   \
        mlkem_esp32_##L##_check_secret_key,                                  \
        mlkem_esp32_##L##_public_key_from_secret_key                         \
  }

/********************************* Checks **********************************/

/* The checks made so far, and what is being checked now. */
struct Tally {
  const char *current;
  int checks, failures;
};

inline Tally &tally() {
  static Tally t = {"", 0, 0};
  return t;
}

/* Returns ok, for a test that cannot go on without it. */
inline bool expect(bool ok, const std::string &what) {
  Tally &t = tally();
  t.checks++;
  if (!ok) {
    t.failures++;
    std::printf("  [FAIL] %s: %s\n", t.current, what.c_str());
  }
  return ok;
}

/* The last lines of every test, and its exit status. */
inline int verdict() {
  std::printf("%d checks, %d failed\n", tally().checks, tally().failures);
  std::printf("%s\n", tally().failures == 0 ? "ALL PASSED" : "FAILED");
  return tally().failures == 0 ? 0 : 1;
}

inline std::string describe(const std::string &what, const char *detail,
                            long n) {
  return what + " (" + detail + " " + std::to_string(n) + ")";
}

/* A heap block of exactly n bytes. */
class Buf {
 public:
  explicit Buf(size_t n = 0, uint8_t fill = 0)
      : n_(n), p_(new uint8_t[n]) {
    std::memset(p_, fill, n);
  }
  Buf(const Buf &other) : n_(other.n_), p_(new uint8_t[other.n_]) {
    std::memcpy(p_, other.p_, n_);
  }
  Buf &operator=(const Buf &other) {
    if (this != &other) {
      uint8_t *p = new uint8_t[other.n_];
      std::memcpy(p, other.p_, other.n_);
      delete[] p_;
      p_ = p;
      n_ = other.n_;
    }
    return *this;
  }
  ~Buf() { delete[] p_; }

  uint8_t *data() { return p_; }
  const uint8_t *data() const { return p_; }
  size_t size() const { return n_; }
  uint8_t &operator[](size_t i) { return p_[i]; }

  bool operator==(const Buf &other) const {
    return n_ == other.n_ && std::memcmp(p_, other.p_, n_) == 0;
  }
  bool operator!=(const Buf &other) const { return !(*this == other); }

  bool allZero() const {
    for (size_t i = 0; i < n_; i++) {
      if (p_[i] != 0) {
        return false;
      }
    }
    return true;
  }

  /* The first n bytes of this block, followed by zeros if n is larger. */
  Buf resized(size_t n) const {
    Buf out(n, 0);
    std::memcpy(out.p_, p_, n < n_ ? n : n_);
    return out;
  }

 private:
  size_t n_;
  uint8_t *p_;
};

/******************************* Operations ********************************/

enum Kind {
  KEYPAIR,
  KEYPAIR_FROM_SEED,
  ENCAPSULATE,
  DECAPSULATE,
  CHECK_PUBLIC_KEY,
  CHECK_SECRET_KEY,
  PUBLIC_KEY_FROM_SECRET_KEY,
  KINDS
};

inline const char *kindName(Kind kind) {
  static const char *const names[KINDS] = {
    "keypair",          "keypair from seed", "encapsulate",
    "decapsulate",      "check public key",  "check secret key",
    "public key from secret key"};
  return names[kind];
}

/* The result of one call and its output buffers. */
struct Call {
  int ret;
  Buf out1, out2;
  bool wiped() const { return out1.allZero() && out2.allZero(); }
};

/*
 * Call operation kind of api. in1 and in2 are its inputs, in the order of
 * the parameters, and are passed with their own lengths: the caller makes
 * them too short or too long. The outputs have the size the API asks for
 * and are filled with 0xA5 before the call.
 */
inline Call invoke(const Api &api, Kind kind, const Buf &in1 = Buf(),
                   const Buf &in2 = Buf()) {
  Call call;
  switch (kind) {
    case KEYPAIR:
      call.out1 = Buf(api.pkBytes, 0xA5);
      call.out2 = Buf(api.skBytes, 0xA5);
      call.ret = api.keypair(call.out1.data(), call.out2.data());
      break;
    case KEYPAIR_FROM_SEED:
      call.out1 = Buf(api.pkBytes, 0xA5);
      call.out2 = Buf(api.skBytes, 0xA5);
      call.ret = api.keypairFromSeed(call.out1.data(), call.out2.data(),
                                     in1.data(), in1.size());
      break;
    case ENCAPSULATE:
      call.out1 = Buf(api.ctBytes, 0xA5);
      call.out2 = Buf(api.ssBytes, 0xA5);
      call.ret = api.encapsulate(call.out1.data(), call.out2.data(),
                                 in1.data(), in1.size());
      break;
    case DECAPSULATE:
      call.out1 = Buf(api.ssBytes, 0xA5);
      call.ret = api.decapsulate(call.out1.data(), in1.data(), in1.size(),
                                 in2.data(), in2.size());
      break;
    case CHECK_PUBLIC_KEY:
      call.ret = api.checkPublicKey(in1.data(), in1.size());
      break;
    case CHECK_SECRET_KEY:
      call.ret = api.checkSecretKey(in1.data(), in1.size());
      break;
    case PUBLIC_KEY_FROM_SECRET_KEY:
      call.out1 = Buf(api.pkBytes, 0xA5);
      call.ret = api.publicKeyFromSecretKey(call.out1.data(), in1.data(),
                                            in1.size());
      break;
    default:
      std::abort();
  }
  return call;
}

/* Valid material of one parameter set. */
struct Material {
  Buf pk, sk, ct, ss, seed;
};

/* The valid inputs of operation kind. */
inline void inputsOf(Kind kind, const Material &m, Buf *in1, Buf *in2) {
  *in1 = Buf();
  *in2 = Buf();
  switch (kind) {
    case KEYPAIR_FROM_SEED:
      *in1 = m.seed;
      break;
    case ENCAPSULATE:
    case CHECK_PUBLIC_KEY:
      *in1 = m.pk;
      break;
    case DECAPSULATE:
      *in1 = m.ct;
      *in2 = m.sk;
      break;
    case CHECK_SECRET_KEY:
    case PUBLIC_KEY_FROM_SECRET_KEY:
      *in1 = m.sk;
      break;
    default:
      break;
  }
}

/* Valid material of api, made with the random source registered now. The
 * seed is a fixed pattern. */
inline Material makeMaterial(const Api &api) {
  Material m;
  Call keys = invoke(api, KEYPAIR);
  Call enc = invoke(api, ENCAPSULATE, keys.out1);
  expect(keys.ret == 0 && enc.ret == 0, "valid material");
  m.pk = keys.out1;
  m.sk = keys.out2;
  m.ct = enc.out1;
  m.ss = enc.out2;
  m.seed = Buf(api.seedBytes, 0);
  for (size_t i = 0; i < m.seed.size(); i++) {
    m.seed[i] = static_cast<uint8_t>(0xC0 + i);
  }
  return m;
}

/* The six interfaces: the C API and the C++ classes, three levels each. */
enum { APIS = 6, LEVELS = 3 };

inline const Api *allApis() {
  static const Api apis[APIS] = {
      C_API(512),
      C_API(768),
      C_API(1024),
      classApi<MLKEM512>("C++ classes, ML-KEM-512"),
      classApi<MLKEM768>("C++ classes, ML-KEM-768"),
      classApi<MLKEM1024>("C++ classes, ML-KEM-1024")};
  return apis;
}

#endif /* PORT_API_H */
