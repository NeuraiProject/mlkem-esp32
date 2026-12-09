/*
 * The random source: registration, replacement and return to the default,
 * through mlkem_esp32_set_rng() and mlkem::setRandomSource(); what
 * mlkem_esp32_randombytes() does at its edges; and secureZero().
 *
 *   - with no source registered, the default one is used, with a NULL
 *     context;
 *   - a registered source gets every request, with the context it was
 *     registered with, for all parameter sets and both interfaces, and the
 *     default one is not reached. Its bytes are used as they are: the key
 *     pair is the one generateKeypairFromSeed() gives for them;
 *   - registering another source replaces the first one;
 *   - registering NULL brings the default back and drops the context.
 *
 * Whether the wipe of secureZero() survives the compiler is checked on the
 * machine code of wipe_check.cpp, by run.sh.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <cstdio>
#include <cstring>
#include <string>

#include "port_api.h"
#include "rng_host.h"

/* What the core calls for randomness: defined in src/mlkem_esp32.c and
 * declared for the core in src/mlkem_native_config.h. */
extern "C" int mlkem_esp32_randombytes(uint8_t *out, size_t outlen);

/* A source that counts up from a first byte, and can be told to fail. */
struct Stream {
  uint8_t next;
  int calls;
  size_t bytes;
  int result; /* what the source returns */
};

static int streamSource(uint8_t *out, size_t outlen, void *context) {
  Stream *s = static_cast<Stream *>(context);
  s->calls++;
  s->bytes += outlen;
  for (size_t i = 0; i < outlen; i++) {
    out[i] = s->next++;
  }
  return s->result;
}

/* n bytes counting up from first: what a Stream hands out. */
static Buf counting(uint8_t first, size_t n) {
  Buf out(n);
  for (size_t i = 0; i < n; i++) {
    out[i] = static_cast<uint8_t>(first + i);
  }
  return out;
}

/* A source that only records the context it is called with. */
static void *seenContext;
static int seenCalls;
static int contextSource(uint8_t *out, size_t outlen, void *context) {
  seenContext = context;
  seenCalls++;
  std::memset(out, 0x11, outlen);
  return 0;
}

static void registration(const Api &api) {
  tally().current = api.name;
  const int before = tally().checks, failedBefore = tally().failures;

  /* No source registered: the default one. */
  mlkem_esp32_set_rng(nullptr, nullptr);
  rng_host_reset();
  Call first = invoke(api, KEYPAIR);
  Call second = invoke(api, KEYPAIR);
  expect(first.ret == 0 && second.ret == 0, "keypair with the default source");
  expect(rng_host_calls() == 2 && rng_host_bytes() == 2 * api.seedBytes,
         "the default source got both requests");
  expect(rng_host_last_context() == nullptr,
         "the default source is called with a NULL context");
  expect(first.out1 != second.out1 && first.out2 != second.out2,
         "two key pairs from the default source differ");

  /* A registered source gets the requests, and its bytes are the seed. */
  Stream a = {0x00, 0, 0, 0};
  mlkem_esp32_set_rng(streamSource, &a);
  rng_host_reset();
  Call fromA = invoke(api, KEYPAIR);
  Call seededA = invoke(api, KEYPAIR_FROM_SEED, counting(0x00, api.seedBytes));
  expect(fromA.ret == 0 && seededA.ret == 0, "keypair with a registered source");
  expect(a.calls == 1 && a.bytes == api.seedBytes,
         "the registered source got the request, with its context");
  expect(rng_host_calls() == 0,
         "the default source is not reached while another is registered");
  expect(fromA.out1 == seededA.out1 && fromA.out2 == seededA.out2,
         "the bytes of the source are the seed of the key pair");

  Call enc = invoke(api, ENCAPSULATE, fromA.out1);
  Call dec = invoke(api, DECAPSULATE, enc.out1, fromA.out2);
  expect(enc.ret == 0 && a.calls == 2 &&
             a.bytes == api.seedBytes + api.ssBytes,
         "encapsulate asks the registered source too");
  expect(dec.ret == 0 && dec.out1 == enc.out2 && a.calls == 2,
         "decapsulate gives the secret and asks for no randomness");

  /* Another source replaces it. */
  Stream b = {0x80, 0, 0, 0};
  mlkem_esp32_set_rng(streamSource, &b);
  Call fromB = invoke(api, KEYPAIR);
  Call seededB = invoke(api, KEYPAIR_FROM_SEED, counting(0x80, api.seedBytes));
  expect(fromB.ret == 0 && b.calls == 1 && a.calls == 2,
         "a second registration replaces the first");
  expect(seededB.ret == 0 && fromB.out1 == seededB.out1 &&
             fromB.out2 == seededB.out2 && fromB.out1 != fromA.out1,
         "the key pair comes from the bytes of the second source");
  expect(rng_host_calls() == 0, "the default source is still not reached");

  /* NULL brings the default back; the context given with it is dropped. */
  mlkem_esp32_set_rng(nullptr, &a);
  rng_host_reset();
  Call restored = invoke(api, KEYPAIR);
  expect(restored.ret == 0 && rng_host_calls() == 1 && a.calls == 2 &&
             b.calls == 1,
         "registering NULL restores the default source");
  expect(rng_host_last_context() == nullptr,
         "the default source is called with a NULL context after that");

  /* The same through mlkem::setRandomSource(). */
  mlkem::RandomSource typed = streamSource;
  Stream c = {0x40, 0, 0, 0};
  mlkem::setRandomSource(typed, &c);
  rng_host_reset();
  Call fromC = invoke(api, KEYPAIR);
  Call seededC = invoke(api, KEYPAIR_FROM_SEED, counting(0x40, api.seedBytes));
  expect(fromC.ret == 0 && c.calls == 1 && rng_host_calls() == 0 &&
             seededC.ret == 0 && fromC.out1 == seededC.out1 &&
             fromC.out2 == seededC.out2,
         "setRandomSource registers a source with its context");
  seenContext = &c;
  seenCalls = 0;
  mlkem::setRandomSource(contextSource);
  Call noContext = invoke(api, KEYPAIR);
  expect(noContext.ret == 0 && seenCalls == 1 && seenContext == nullptr &&
             c.calls == 1,
         "setRandomSource without a context passes nullptr");
  mlkem::setRandomSource(nullptr);
  rng_host_reset();
  Call defaultAgain = invoke(api, KEYPAIR);
  expect(defaultAgain.ret == 0 && rng_host_calls() == 1 && seenCalls == 1,
         "setRandomSource(nullptr) restores the default source");

  std::printf("  [%s] %s: registration, %d checks\n",
              tally().failures == failedBefore ? "PASS" : "FAIL", api.name,
              tally().checks - before);
}

static void randombytesEdges() {
  tally().current = "mlkem_esp32_randombytes";
  const int before = tally().checks, failedBefore = tally().failures;

  Stream s = {0x20, 0, 0, 0};
  mlkem_esp32_set_rng(streamSource, &s);
  rng_host_reset();

  Buf out(16, 0xA5);
  expect(mlkem_esp32_randombytes(out.data(), 0) == 0 && s.calls == 0 &&
             out == Buf(16, 0xA5),
         "no bytes asked for: 0, the source is not called, nothing written");
  expect(mlkem_esp32_randombytes(nullptr, 0) == 0 && s.calls == 0,
         "no bytes asked for and no buffer: 0, the source is not called");
  expect(mlkem_esp32_randombytes(nullptr, 16) == -1 && s.calls == 0,
         "no buffer: -1, the source is not called");

  expect(mlkem_esp32_randombytes(out.data(), out.size()) == 0 &&
             s.calls == 1 && s.bytes == 16 && out == counting(0x20, 16),
         "the bytes of the source, in one call of the size asked for");

  Buf large(4096, 0xA5);
  expect(mlkem_esp32_randombytes(large.data(), large.size()) == 0 &&
             s.calls == 2 && s.bytes == 16 + 4096 &&
             large == counting(0x30, 4096),
         "a large request goes to the source in one call");

  const int results[] = {-1, 1, 7};
  for (size_t i = 0; i < 3; i++) {
    Stream failing = {0x01, 0, 0, results[i]};
    mlkem_esp32_set_rng(streamSource, &failing);
    Buf wiped(16, 0xA5);
    expect(mlkem_esp32_randombytes(wiped.data(), wiped.size()) == -1 &&
               failing.calls == 1,
           describe("a source that fails gives -1", "source returns",
                    results[i]));
    expect(wiped.allZero(),
           describe("what a failed source wrote is wiped", "source returns",
                    results[i]));
  }

  mlkem_esp32_set_rng(nullptr, nullptr);
  rng_host_reset();
  rng_host_fail_on(1);
  Buf wiped(16, 0xA5);
  expect(mlkem_esp32_randombytes(wiped.data(), wiped.size()) == -1 &&
             rng_host_calls() == 1 && wiped.allZero(),
         "the default source failing gives -1 and a wiped buffer");
  rng_host_reset();
  expect(mlkem_esp32_randombytes(wiped.data(), wiped.size()) == 0 &&
             rng_host_calls() == 1 && rng_host_bytes() == 16 &&
             s.calls == 2,
         "the default source is used when none is registered");
  expect(rng_host_calls() == 1 && s.bytes == 16 + 4096,
         "the source registered before gets nothing more");

  std::printf("  [%s] mlkem_esp32_randombytes: %d checks\n",
              tally().failures == failedBefore ? "PASS" : "FAIL",
              tally().checks - before);
}

/* A wipe touches the bytes it is given and no others. */
static void wiping() {
  tally().current = "secureZero";
  const int before = tally().checks, failedBefore = tally().failures;

  typedef void (*Wipe)(void *, size_t);
  const Wipe wipes[] = {mlkem_esp32_secure_zero, mlkem::secureZero,
                        MLKEM512::secureZero, MLKEM768::secureZero,
                        MLKEM1024::secureZero};
  const char *const names[] = {"mlkem_esp32_secure_zero", "mlkem::secureZero",
                               "MLKEM512::secureZero", "MLKEM768::secureZero",
                               "MLKEM1024::secureZero"};
  const size_t sizes[] = {1, 32, 64, 3168};
  for (size_t w = 0; w < 5; w++) {
    for (size_t i = 0; i < 4; i++) {
      const size_t n = sizes[i];
      Buf block(n + 16, 0xA5);
      wipes[w](block.data() + 8, n);
      bool inside = true, outside = true;
      for (size_t j = 0; j < block.size(); j++) {
        if (j >= 8 && j < 8 + n) {
          inside = inside && block[j] == 0;
        } else {
          outside = outside && block[j] == 0xA5;
        }
      }
      expect(inside && outside,
             describe(std::string(names[w]) +
                          " zeroes the bytes given and no others",
                      "length", static_cast<long>(n)));
    }
    Buf untouched(8, 0xA5);
    wipes[w](untouched.data(), 0);
    wipes[w](nullptr, 0);
    wipes[w](nullptr, 8);
    expect(untouched == Buf(8, 0xA5),
           std::string(names[w]) + " does nothing with no bytes or no buffer");
  }

  std::printf("  [%s] secureZero: %d checks\n",
              tally().failures == failedBefore ? "PASS" : "FAIL",
              tally().checks - before);
}

int main() {
  const Api *apis = allApis();
  for (size_t i = 0; i < APIS; i++) {
    registration(apis[i]);
  }
  randombytesEdges();
  wiping();
  mlkem_esp32_set_rng(nullptr, nullptr);
  return verdict();
}
