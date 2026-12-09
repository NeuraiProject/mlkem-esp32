/*
 * Allocation failures and working memory, after mlkem-native's
 * test/src/test_alloc.c, through the API of the port: both interfaces,
 * ML-KEM-512, 768 and 1024.
 *
 * For every operation:
 *
 *   - a first pass counts its allocations;
 *   - then each of them is made to fail in turn: the operation returns
 *     MLK_ERR_OUT_OF_MEMORY, leaves nothing allocated and leaves its
 *     outputs zero;
 *   - the same operation succeeds right after, with the same result where
 *     the result does not depend on randomness;
 *   - the most bytes it had on request at once stay within the limit that
 *     mlkem-native publishes for its group, MLK_TOTAL_ALLOC_<level>_KEYPAIR,
 *     _ENCAPS or _DECAPS.
 *
 * And for every group, the largest figure among its operations is exactly
 * that constant, and the largest of all is MLK_TOTAL_ALLOC_<level>: the
 * numbers the documentation gives for the heap an operation needs are the
 * ones this build asks for. The groups are those of test_alloc.c, which
 * counts the two key checks with key generation.
 *
 * The allocator of the test (alloc_host.c) also stops the program if a
 * block is freed out of order or with a size other than the one asked.
 *
 * The bytes counted are the ones asked for, each request rounded up to the
 * core's alignment, as mlkem-native counts them. What a heap spends on top
 * of that can only be measured on the board.
 *
 * With MLKEM_ESP32_USE_STACK there is no allocator: the test checks that it
 * is never called.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <cstdio>
#include <string>

#include "alloc_host.h"
#include "port_api.h"

#if !defined(MLKEM_ESP32_USE_STACK)

enum Group { GROUP_KEYPAIR, GROUP_ENCAPS, GROUP_DECAPS, GROUPS };
static const char *const groupNames[GROUPS] = {"KEYPAIR", "ENCAPS", "DECAPS"};

/* The group mlkem-native counts each operation in. publicKeyFromSecretKey()
 * is the secret key check followed by a copy. */
static Group groupOf(Kind kind) {
  switch (kind) {
    case ENCAPSULATE:
      return GROUP_ENCAPS;
    case DECAPSULATE:
      return GROUP_DECAPS;
    default:
      return GROUP_KEYPAIR;
  }
}

struct Limits {
  size_t group[GROUPS];
  size_t total;
};

#define LIMITS(L)                                                    \
  {                                                                  \
    {MLK_TOTAL_ALLOC_##L##_KEYPAIR, MLK_TOTAL_ALLOC_##L##_ENCAPS,    \
     MLK_TOTAL_ALLOC_##L##_DECAPS},                                  \
        MLK_TOTAL_ALLOC_##L                                          \
  }

static Limits limitsOf(const Api &api) {
  static const Limits limits512 = LIMITS(512);
  static const Limits limits768 = LIMITS(768);
  static const Limits limits1024 = LIMITS(1024);
  switch (api.pkBytes) {
    case MLKEM512_PUBLICKEYBYTES:
      return limits512;
    case MLKEM768_PUBLICKEYBYTES:
      return limits768;
    default:
      return limits1024;
  }
}

#endif /* !MLKEM_ESP32_USE_STACK */

static void level(const Api &api) {
  tally().current = api.name;
  const int failedBefore = tally().failures;
  std::printf("  %s\n", api.name);

  alloc_host_reset(0);
  const Material m = makeMaterial(api);
#if !defined(MLKEM_ESP32_USE_STACK)
  const Limits limits = limitsOf(api);
  size_t peaks[GROUPS] = {0, 0, 0};
  size_t highest = 0;
#endif

  for (int k = 0; k < KINDS; k++) {
    const Kind kind = static_cast<Kind>(k);
    const std::string name = kindName(kind);
    Buf in1, in2;
    inputsOf(kind, m, &in1, &in2);

    /* First pass: count. */
    alloc_host_reset(0);
    const Call clean = invoke(api, kind, in1, in2);
    const int allocations = alloc_host_calls();
    const size_t peak = alloc_host_requested_peak();
    expect(clean.ret == 0, name + ": succeeds");
    expect(alloc_host_outstanding() == 0,
           name + ": leaves nothing allocated");

#if defined(MLKEM_ESP32_USE_STACK)
    expect(allocations == 0 && peak == 0,
           name + ": the stack build calls no allocator");
#else
    const Group group = groupOf(kind);
    expect(allocations > 0, name + ": works in allocated memory");

    /* Second pass: each allocation fails in turn. */
    for (int n = 1; n <= allocations; n++) {
      alloc_host_reset(n);
      const Call failed = invoke(api, kind, in1, in2);
      expect(failed.ret == MLK_ERR_OUT_OF_MEMORY,
             describe(name + ": returns MLK_ERR_OUT_OF_MEMORY",
                      "failed allocation", n));
      expect(failed.wiped(),
             describe(name + ": outputs are zero", "failed allocation", n));
      expect(alloc_host_outstanding() == 0,
             describe(name + ": leaves nothing allocated",
                      "failed allocation", n));
    }

    /* The failures left nothing behind that the next call trips on. */
    alloc_host_reset(0);
    const Call again = invoke(api, kind, in1, in2);
    expect(again.ret == 0, name + ": succeeds after the failures");
    if (kind != KEYPAIR && kind != ENCAPSULATE) {
      expect(again.out1 == clean.out1 && again.out2 == clean.out2,
             name + ": the same result after the failures");
    }
    expect(alloc_host_calls() == allocations &&
               alloc_host_requested_peak() == peak,
           name + ": the same allocations every time");

    expect(peak <= limits.group[group],
           name + ": " + std::to_string(peak) + " bytes, limit " +
               std::to_string(limits.group[group]));
    if (peak > peaks[group]) {
      peaks[group] = peak;
    }
    if (peak > highest) {
      highest = peak;
    }
    std::printf("    %-28s %2d allocations, %5zu bytes at most, "
                "MLK_TOTAL_ALLOC_*_%s is %zu\n",
                name.c_str(), allocations, peak, groupNames[group],
                limits.group[group]);
#endif
  }

#if !defined(MLKEM_ESP32_USE_STACK)
  for (int g = 0; g < GROUPS; g++) {
    expect(peaks[g] == limits.group[g],
           std::string("the most asked for by the operations of ") +
               groupNames[g] + " is " + std::to_string(peaks[g]) +
               " bytes, the constant says " +
               std::to_string(limits.group[g]));
  }
  expect(highest == limits.total,
         "the most asked for by any operation is " + std::to_string(highest) +
             " bytes, MLK_TOTAL_ALLOC says " + std::to_string(limits.total));
#endif

  std::printf("  [%s] %s\n",
              tally().failures == failedBefore ? "PASS" : "FAIL", api.name);
}

int main() {
  const Api *apis = allApis();
  for (size_t i = 0; i < APIS; i++) {
    level(apis[i]);
  }
#if defined(MLKEM_ESP32_USE_STACK)
  std::printf("  [note] stack build: there is no allocation to fail\n");
#endif
  return verdict();
}
