/*
 * Failures of the random source, after mlkem-native's
 * test/src/test_rng_fail.c, through the API of the port: both interfaces,
 * ML-KEM-512, 768 and 1024.
 *
 * For every operation, a first pass counts its requests for randomness;
 * then each of them is made to fail in turn. The operation must return
 * MLK_ERR_RNG_FAIL, leave its outputs zero and leave nothing allocated, and
 * the same operation must succeed right after.
 *
 * mlkem-native's test replaces randombytes(). Here the randomness reaches
 * the core through the port, so it is made to fail in the ways the port can
 * see it fail:
 *
 *   - the default source, with no source registered. On an ESP32 it cannot
 *     fail (esp_fill_random() returns nothing); the one of the test can;
 *   - a registered source, returning each of several non-zero values. The
 *     library promises MLK_ERR_RNG_FAIL for all of them, not the value.
 *
 * A source that fails has filled the buffer first: none of it may come out.
 *
 * Key generation and encapsulation must have a request to fail; the other
 * operations must ask for no randomness at all.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <climits>
#include <cstdio>
#include <cstring>
#include <string>

#include "alloc_host.h"
#include "port_api.h"
#include "rng_host.h"

/* The registered source of this test: real random bytes, counted, with one
 * call that fails with a given value. */
struct Source {
  int calls;
  int failOn;   /* this call fails (1 = the next one); 0 = never */
  int failWith; /* what it returns then */
};
static Source source;

static int testSource(uint8_t *out, size_t outlen, void *context) {
  Source *s = static_cast<Source *>(context);
  s->calls++;
  if (s->failOn != 0 && s->calls == s->failOn) {
    std::memset(out, 0x5A, outlen);
    return s->failWith;
  }
  return mlkem_esp32_default_rng(out, outlen, nullptr);
}

/* One way for the randomness to fail. */
struct Way {
  const char *name;
  bool registered; /* false: the default source fails */
  int value;       /* what the registered source returns */
};
static const Way ways[] = {
    {"the default source fails", false, 0},
    {"a registered source returns -1", true, -1},
    {"a registered source returns 1", true, 1},
    {"a registered source returns INT_MAX", true, INT_MAX},
    {"a registered source returns INT_MIN", true, INT_MIN}};
enum { WAYS = sizeof ways / sizeof ways[0] };

/* Start counting again, with the n-th request failing; 0 for none. */
static void arm(const Way &way, int n) {
  rng_host_reset();
  alloc_host_reset(0);
  source.calls = 0;
  source.failOn = 0;
  source.failWith = way.value;
  if (way.registered) {
    source.failOn = n;
    mlkem_esp32_set_rng(testSource, &source);
  } else {
    rng_host_fail_on(n);
    mlkem_esp32_set_rng(nullptr, nullptr);
  }
}

static int requests(const Way &way) {
  return way.registered ? source.calls : rng_host_calls();
}

static void level(const Api &api) {
  tally().current = api.name;
  const int before = tally().checks, failedBefore = tally().failures;

  arm(ways[0], 0);
  const Material m = makeMaterial(api);
  int points[KINDS];

  for (int k = 0; k < KINDS; k++) {
    const Kind kind = static_cast<Kind>(k);
    Buf in1, in2;
    inputsOf(kind, m, &in1, &in2);
    points[k] = 0;

    for (int w = 0; w < WAYS; w++) {
      const Way &way = ways[w];
      const std::string name =
          std::string(kindName(kind)) + ", " + way.name;

      /* First pass: count. */
      arm(way, 0);
      const Call clean = invoke(api, kind, in1, in2);
      const int count = requests(way);
      expect(clean.ret == 0, name + ": succeeds when nothing fails");
      if (kind == KEYPAIR || kind == ENCAPSULATE) {
        expect(count > 0, name + ": asks for randomness");
      } else {
        expect(count == 0, name + ": asks for no randomness");
      }
      if (w == 0) {
        points[k] = count;
      }
      expect(count == points[k],
             name + ": the same requests from either source");

      /* Second pass: each request fails in turn. */
      for (int n = 1; n <= count; n++) {
        arm(way, n);
        const Call failed = invoke(api, kind, in1, in2);
        expect(failed.ret == MLK_ERR_RNG_FAIL,
               describe(name + ": returns MLK_ERR_RNG_FAIL",
                        "failed request", n));
        expect(failed.wiped(),
               describe(name + ": outputs are zero", "failed request", n));
        expect(alloc_host_outstanding() == 0,
               describe(name + ": leaves nothing allocated",
                        "failed request", n));
      }

      /* The failures left nothing behind that the next call trips on. */
      arm(way, 0);
      const Call again = invoke(api, kind, in1, in2);
      expect(again.ret == 0 && !(again.out1.size() != 0 && again.wiped()),
             name + ": succeeds after the failures");
    }
  }

  std::printf("  [%s] %s: %d checks;", tally().failures == failedBefore
                                            ? "PASS"
                                            : "FAIL",
              api.name, tally().checks - before);
  for (int k = 0; k < KINDS; k++) {
    if (points[k] != 0) {
      std::printf(" %s %d,", kindName(static_cast<Kind>(k)), points[k]);
    }
  }
  std::printf(" the others no request\n");
}

int main() {
  std::printf("  requests for randomness made to fail in %d ways each:\n",
              static_cast<int>(WAYS));
  for (int w = 0; w < WAYS; w++) {
    std::printf("    %s\n", ways[w].name);
  }
  const Api *apis = allApis();
  for (size_t i = 0; i < APIS; i++) {
    level(apis[i]);
  }
  mlkem_esp32_set_rng(nullptr, nullptr);
  return verdict();
}
