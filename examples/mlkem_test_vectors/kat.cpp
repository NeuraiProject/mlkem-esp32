/*
 * kat.cpp - mlkem-native's known-answer test (KAT), through the public API
 *
 * See kat.h. The procedure and the format of the text are the ones of
 * test/src/gen_KAT.c in mlkem-native; the randomness of each iteration,
 * which that program derives from its seed with SHAKE-256, comes computed
 * in kat_data.h.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "kat.h"

#include <string.h>

#include <MLKEM1024.h>
#include <MLKEM512.h>
#include <MLKEM768.h>

#include "kat_data.h"
#include "test_random.h"

namespace kat {
namespace {

/* Each iteration has the seed of a key generation followed by the
 * randomness of an encapsulation. */
static_assert(KAT_COINS_BYTES == MLKEM768::SEED_SIZE + testrandom::BYTES,
              "kat_data.h does not have the layout this file expects");

/* Keys and ciphertext, sized for ML-KEM-1024: 6304 bytes, too much for the
 * stack of a task. They hold test values, never a key in use. */
uint8_t pk[MLKEM1024::PUBLIC_KEY_SIZE];
uint8_t sk[MLKEM1024::SECRET_KEY_SIZE];
uint8_t ct[MLKEM1024::CIPHERTEXT_SIZE];

/* The text, on its way to the output function. */
class Text {
 public:
  Text(Output output, void *context)
      : output_(output), context_(context), bytes_(0), code_(0) {}

  /* One line, as gen_KAT.c prints it: "label = ", the bytes in lowercase
   * hexadecimal, and a line feed. Returns false if the output function
   * stopped the test. */
  bool line(const char *label, const uint8_t *data, size_t size) {
    static const char digits[] = "0123456789abcdef";
    /* The hexadecimal goes out in pieces of 64 characters. */
    uint8_t piece[64];
    if (!put(reinterpret_cast<const uint8_t *>(label), strlen(label)) ||
        !put(reinterpret_cast<const uint8_t *>(" = "), 3)) {
      return false;
    }
    size_t used = 0;
    for (size_t i = 0; i < size; i++) {
      piece[used++] = static_cast<uint8_t>(digits[data[i] >> 4]);
      piece[used++] = static_cast<uint8_t>(digits[data[i] & 0x0F]);
      if (used == sizeof(piece)) {
        if (!put(piece, used)) {
          return false;
        }
        used = 0;
      }
    }
    return put(piece, used) && put(reinterpret_cast<const uint8_t *>("\n"), 1);
  }

  size_t bytes() const { return bytes_; }
  int code() const { return code_; }

 private:
  bool put(const uint8_t *text, size_t len) {
    if (len == 0) {
      return true;
    }
    code_ = output_(text, len, context_);
    if (code_ != 0) {
      return false;
    }
    bytes_ += len;
    return true;
  }

  Output output_;
  void *context_;
  size_t bytes_;
  int code_;
};

/* Bytes of one line: "xx = ", two characters per byte, and the line feed. */
size_t lineBytes(size_t size) { return 5 + 2 * size + 1; }

template <typename Kem>
size_t textBytesOf() {
  return KAT_ITERATIONS *
         (lineBytes(Kem::PUBLIC_KEY_SIZE) + lineBytes(Kem::SECRET_KEY_SIZE) +
          lineBytes(Kem::CIPHERTEXT_SIZE) + lineBytes(Kem::SHARED_SECRET_SIZE));
}

Result stopped(Status status, unsigned iteration, int code, const Text &text) {
  Result result = {status, iteration, code, text.bytes()};
  return result;
}

template <typename Kem>
Result runFor(Output output, void *context) {
  Text text(output, context);
  uint8_t ss1[Kem::SHARED_SECRET_SIZE];
  uint8_t ss2[Kem::SHARED_SECRET_SIZE];

  /* From here to the end of this function, by any of its returns, the
   * library takes its randomness from the test source. */
  testrandom::Session session;

  for (unsigned i = 0; i < KAT_ITERATIONS; i++) {
    const uint8_t *seed = kat_coins[i];
    const uint8_t *randomness = kat_coins[i] + Kem::SEED_SIZE;

    int ret = Kem::generateKeypairFromSeed(pk, sk, seed, Kem::SEED_SIZE);
    if (ret != 0) {
      return stopped(KEYGEN_FAILED, i, ret, text);
    }
    if (!text.line("pk", pk, Kem::PUBLIC_KEY_SIZE) ||
        !text.line("sk", sk, Kem::SECRET_KEY_SIZE)) {
      return stopped(OUTPUT_STOPPED, i, text.code(), text);
    }

    testrandom::provide(randomness);
    ret = Kem::encapsulate(ct, ss1, pk, Kem::PUBLIC_KEY_SIZE);
    if (ret != 0) {
      return stopped(ENCAPSULATE_FAILED, i, ret, text);
    }
    if (!text.line("ct", ct, Kem::CIPHERTEXT_SIZE)) {
      return stopped(OUTPUT_STOPPED, i, text.code(), text);
    }

    ret = Kem::decapsulate(ss2, ct, Kem::CIPHERTEXT_SIZE, sk,
                           Kem::SECRET_KEY_SIZE);
    if (ret != 0) {
      return stopped(DECAPSULATE_FAILED, i, ret, text);
    }
    if (memcmp(ss1, ss2, sizeof(ss1)) != 0) {
      return stopped(SECRETS_DIFFER, i, 0, text);
    }
    if (!text.line("ss", ss1, sizeof(ss1))) {
      return stopped(OUTPUT_STOPPED, i, text.code(), text);
    }
  }

  if (text.bytes() != textBytesOf<Kem>()) {
    return stopped(WRONG_LENGTH, KAT_ITERATIONS - 1, 0, text);
  }
  return stopped(PASSED, KAT_ITERATIONS - 1, 0, text);
}

} /* namespace */

Result run(unsigned parameterSet, Output output, void *context) {
  switch (parameterSet) {
    case 512:
      return runFor<MLKEM512>(output, context);
    case 768:
      return runFor<MLKEM768>(output, context);
    case 1024:
      return runFor<MLKEM1024>(output, context);
    default: {
      Result result = {UNKNOWN_PARAMETER_SET, 0, 0, 0};
      return result;
    }
  }
}

unsigned iterations() { return KAT_ITERATIONS; }

size_t textBytes(unsigned parameterSet) {
  switch (parameterSet) {
    case 512:
      return textBytesOf<MLKEM512>();
    case 768:
      return textBytesOf<MLKEM768>();
    case 1024:
      return textBytesOf<MLKEM1024>();
    default:
      return 0;
  }
}

const uint8_t *sha256(unsigned parameterSet) {
  switch (parameterSet) {
    case 512:
      return kat_sha256_512;
    case 768:
      return kat_sha256_768;
    case 1024:
      return kat_sha256_1024;
    default:
      return NULL;
  }
}

const char *statusText(Status status) {
  switch (status) {
    case PASSED:
      return "passed";
    case UNKNOWN_PARAMETER_SET:
      return "not a parameter set";
    case KEYGEN_FAILED:
      return "key generation failed";
    case ENCAPSULATE_FAILED:
      return "encapsulation failed";
    case DECAPSULATE_FAILED:
      return "decapsulation failed";
    case SECRETS_DIFFER:
      return "the two shared secrets differ";
    case OUTPUT_STOPPED:
      return "the output function stopped the test";
    case WRONG_LENGTH:
      return "the text does not have the expected length";
  }
  return "?";
}

} /* namespace kat */
