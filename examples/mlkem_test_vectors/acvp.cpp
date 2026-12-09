/*
 * acvp.cpp - NIST ACVP test cases for ML-KEM, through the public API
 *
 * See acvp.h. The byte strings of acvp_vectors.h are hexadecimal text, as
 * in the NIST files. Inputs are decoded into the buffers below; expected
 * outputs are compared against the text as it is.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "acvp.h"

#include <string.h>

#include <MLKEM1024.h>
#include <MLKEM512.h>
#include <MLKEM768.h>

#include "acvp_vectors.h"
#include "test_random.h"

namespace acvp {
namespace {

/* Keys and ciphertext, sized for ML-KEM-1024: 6304 bytes, too much for the
 * stack of a task. They hold test values, never a key in use. */
uint8_t pk[MLKEM1024::PUBLIC_KEY_SIZE];
uint8_t sk[MLKEM1024::SECRET_KEY_SIZE];
uint8_t ct[MLKEM1024::CIPHERTEXT_SIZE];

const size_t NOT_DECODED = static_cast<size_t>(-1);

/* The value of a hexadecimal digit, or -1. */
int digit(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}

/* Decode hex into out, which has room for cap bytes. Returns the number of
 * bytes, or NOT_DECODED if hex is NULL, is not hexadecimal or does not
 * fit. */
size_t decode(const char *hex, uint8_t *out, size_t cap) {
  if (hex == NULL) {
    return NOT_DECODED;
  }
  size_t n = 0;
  for (; hex[0] != '\0'; hex += 2, n++) {
    int high = digit(hex[0]);
    int low = hex[1] == '\0' ? -1 : digit(hex[1]);
    if (high < 0 || low < 0 || n == cap) {
      return NOT_DECODED;
    }
    out[n] = static_cast<uint8_t>(high * 16 + low);
  }
  return n;
}

/* Whether hex is the hexadecimal text of the len bytes at data. */
bool matches(const char *hex, const uint8_t *data, size_t len) {
  if (hex == NULL || strlen(hex) != 2 * len) {
    return false;
  }
  for (size_t i = 0; i < len; i++) {
    if (digit(hex[2 * i]) != (data[i] >> 4) ||
        digit(hex[2 * i + 1]) != (data[i] & 0x0F)) {
      return false;
    }
  }
  return true;
}

/*
 * What a key check returned, against what the case expects. A key is
 * rejected only when the check says that the key is invalid: a check that
 * fails for another reason, such as lack of memory, has not rejected it.
 */
const char *verdict(int ret, int rejection, bool valid) {
  if (ret != 0 && ret != rejection) {
    return "the key check could not be made";
  }
  if (valid) {
    return ret == 0 ? NULL : "a valid key was rejected";
  }
  return ret == 0 ? "an invalid key was accepted" : NULL;
}

/*
 * Run one case with the class of its parameter set. Returns NULL if the
 * library did what the case expects, or what went wrong.
 */
template <typename Kem>
const char *runCase(vector_kind_t kind, const vector_case_t &c) {
  uint8_t seed[Kem::SEED_SIZE];
  uint8_t randomness[testrandom::BYTES];
  uint8_t ss[Kem::SHARED_SECRET_SIZE];
  size_t pklen, sklen, ctlen;

  if (kind == VECTOR_CHECK_PK) {
    pklen = decode(c.pk, pk, sizeof(pk));
    if (pklen == NOT_DECODED) {
      return "cannot read the public key of the case";
    }
    return verdict(Kem::checkPublicKey(pk, pklen), MLK_ERR_INVALID_PK,
                   c.valid != 0);
  }
  if (kind == VECTOR_CHECK_SK) {
    sklen = decode(c.sk, sk, sizeof(sk));
    if (sklen == NOT_DECODED) {
      return "cannot read the secret key of the case";
    }
    return verdict(Kem::checkSecretKey(sk, sklen), MLK_ERR_INVALID_SK,
                   c.valid != 0);
  }

  /* The other kinds are operations, and in the NIST files all of them must
   * succeed. */
  if (c.valid == 0) {
    return "a case that expects an operation to fail: not known to this sketch";
  }

  switch (kind) {
    case VECTOR_KEYGEN:
      if (decode(c.seed, seed, sizeof(seed)) != sizeof(seed)) {
        return "cannot read the seed of the case";
      }
      if (Kem::generateKeypairFromSeed(pk, sk, seed, sizeof(seed)) != 0) {
        return "key generation failed";
      }
      if (!matches(c.pk, pk, Kem::PUBLIC_KEY_SIZE)) {
        return "wrong public key";
      }
      if (!matches(c.sk, sk, Kem::SECRET_KEY_SIZE)) {
        return "wrong secret key";
      }
      return NULL;

    case VECTOR_ENCAPS:
      pklen = decode(c.pk, pk, sizeof(pk));
      if (pklen == NOT_DECODED ||
          decode(c.m, randomness, sizeof(randomness)) != sizeof(randomness)) {
        return "cannot read the public key or the randomness of the case";
      }
      testrandom::provide(randomness);
      if (Kem::encapsulate(ct, ss, pk, pklen) != 0) {
        return "encapsulation failed";
      }
      if (!matches(c.ct, ct, Kem::CIPHERTEXT_SIZE)) {
        return "wrong ciphertext";
      }
      if (!matches(c.ss, ss, sizeof(ss))) {
        return "wrong shared secret";
      }
      return NULL;

    case VECTOR_SEED_DECAPS:
    case VECTOR_DECAPS:
      if (kind == VECTOR_SEED_DECAPS) {
        /* The key pair comes as its seed. */
        if (decode(c.seed, seed, sizeof(seed)) != sizeof(seed)) {
          return "cannot read the seed of the case";
        }
        if (Kem::generateKeypairFromSeed(pk, sk, seed, sizeof(seed)) != 0) {
          return "key generation failed";
        }
        sklen = Kem::SECRET_KEY_SIZE;
      } else {
        sklen = decode(c.sk, sk, sizeof(sk));
        if (sklen == NOT_DECODED) {
          return "cannot read the secret key of the case";
        }
        if (c.pk != NULL &&
            Kem::publicKeyFromSecretKey(pk, sk, sklen) != 0) {
          return "the secret key was rejected";
        }
      }
      if (c.pk != NULL && !matches(c.pk, pk, Kem::PUBLIC_KEY_SIZE)) {
        return "wrong public key";
      }
      ctlen = decode(c.ct, ct, sizeof(ct));
      if (ctlen == NOT_DECODED) {
        return "cannot read the ciphertext of the case";
      }
      if (Kem::decapsulate(ss, ct, ctlen, sk, sklen) != 0) {
        return "decapsulation failed";
      }
      if (!matches(c.ss, ss, sizeof(ss))) {
        return "wrong shared secret";
      }
      return NULL;

    default:
      return "a kind of case not known to this sketch";
  }
}

} /* namespace */

Totals run(Report report, void *context) {
  Totals totals = {ACVP_CASES, 0, 0, 0, 0};
  for (unsigned g = 0; g < ACVP_GROUPS; g++) {
    totals.sourceCases += acvp_groups[g].cases;
  }

  /* From here to the end of this function the library takes its randomness
   * from the test source. */
  testrandom::Session session;

  for (unsigned i = 0; i < ACVP_CASES; i++) {
    const vector_case_t &c = acvp_cases[i];
    const vector_group_t &group = acvp_groups[c.group];
    const char *failure;

    if (group.kind == VECTOR_UNSUPPORTED) {
      totals.omitted++;
      failure = group.reason != NULL ? group.reason : "group not understood";
    } else {
      switch (group.level) {
        case 512:
          failure = runCase<MLKEM512>(group.kind, c);
          break;
        case 768:
          failure = runCase<MLKEM768>(group.kind, c);
          break;
        case 1024:
          failure = runCase<MLKEM1024>(group.kind, c);
          break;
        default:
          failure = "not a parameter set";
          break;
      }
      if (failure == NULL) {
        totals.passed++;
      } else {
        totals.failed++;
      }
    }
    if (report != NULL) {
      report(group.file, group.name, c.id, failure, context);
    }
  }
  return totals;
}

const char *title() { return ACVP_TITLE; }

} /* namespace acvp */
