/*
 * Official test vectors, run through the API of the port: the NIST ACVP
 * vectors of ML-KEM and the Wycheproof ones, from the headers written by
 * scripts/gen_acvp_vectors.py and scripts/gen_wycheproof_vectors.py.
 *
 * Which call each kind of case makes and what counts as a pass follows
 * mlkem-native's own programs (test/acvp/acvp_mlkem.c,
 * test/wycheproof/wycheproof_mlkem.c), with one difference: there the test
 * program turns down the inputs of a wrong length, and here every input
 * goes to the library with the length it has in the vector. The library
 * must return MLKEM_ESP32_ERR_INVALID_LENGTH, and the vector must be one
 * the source expects to fail.
 *
 *   key generation       generateKeypairFromSeed(), then generateKeypair()
 *                        with a random source that hands out the seed: the
 *                        same key pair. Then publicKeyFromSecretKey() on
 *                        the expected secret key
 *   seed and ciphertext  the same two calls, then decapsulate() with the
 *                        key generated. A seed of the wrong length ends
 *                        the vector at the first call
 *   encapsulation        encapsulate() with a random source that hands out
 *                        the m of the vector
 *   decapsulation        decapsulate() with the secret key of the vector;
 *                        where it must succeed and the vector has the
 *                        public key, publicKeyFromSecretKey() too
 *   key checks           checkPublicKey(), checkSecretKey()
 *
 * The random source of this test answers one call, of the size the
 * operation is known to ask for (64 bytes to generate a key pair, 32 to
 * encapsulate), and fails any other. The default source must never be
 * reached.
 *
 * A vector and a call are not the same thing, so both are counted. The test
 * fails unless every case read was executed, none was omitted, and the
 * number of cases, of calls to each function and of inputs turned down for
 * their length are the ones written below for the pinned revisions.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "alloc_host.h"
#include "port_api.h"
#include "rng_host.h"

#include "acvp_vectors.h"
#include "wycheproof_vectors.h"

/************************** What must come out *****************************/

/* The inputs a call can be turned down for. */
enum Input { SEED, PUBLIC_KEY, CIPHERTEXT, SECRET_KEY, INPUTS };
static const char *const inputNames[INPUTS] = {"seed", "public key",
                                               "ciphertext", "secret key"};

enum { VECTOR_KINDS = VECTOR_UNSUPPORTED };
static const char *const vectorKindNames[VECTOR_KINDS] = {
    "key generation from a seed", "seed and ciphertext",
    "encapsulation",              "decapsulation with the secret key",
    "public key check",           "secret key check"};

/* The methods of the classes, in the order of Kind in port_api.h. */
static const char *const methodNames[KINDS] = {
    "generateKeypair()", "generateKeypairFromSeed()", "encapsulate()",
    "decapsulate()",     "checkPublicKey()",          "checkSecretKey()",
    "publicKeyFromSecretKey()"};

struct Counts {
  size_t cases;
  size_t vectors[VECTOR_KINDS]; /* by vector_kind_t */
  size_t calls[KINDS];          /* by Kind of port_api.h */
  size_t rejected[INPUTS];      /* MLKEM_ESP32_ERR_INVALID_LENGTH, by input */
};

/*
 * NIST ACVP-Server v1.1.0.44. No case has an input of a wrong length.
 *   generateKeypairFromSeed()   75 key generations + 45 seed and ciphertext
 *   decapsulate()               45 + 111
 *   publicKeyFromSecretKey()    the 75 key generations
 */
static const Counts acvpExpected = {
    501,
    {75, 45, 150, 111, 60, 60},
    {/* generateKeypair */ 120, /* generateKeypairFromSeed */ 120,
     /* encapsulate */ 150, /* decapsulate */ 156, /* checkPublicKey */ 60,
     /* checkSecretKey */ 60, /* publicKeyFromSecretKey */ 75},
    {0, 0, 0, 0}};

/*
 * Wycheproof. 192 cases have one input of a wrong length: 60 seeds, 60
 * public keys, 66 ciphertexts and 6 secret keys.
 *   generateKeypairFromSeed()   300 key generations + 603 seed and
 *                               ciphertext
 *   generateKeypair()           the same, less the 60 seeds turned down
 *   decapsulate()               603 - 60 + 27
 *   publicKeyFromSecretKey()    the 300 key generations + the 9
 *                               decapsulations that must succeed
 */
static const Counts wycheproofExpected = {
    1725,
    {300, 603, 795, 27, 0, 0},
    {/* generateKeypair */ 843, /* generateKeypairFromSeed */ 903,
     /* encapsulate */ 795, /* decapsulate */ 570, /* checkPublicKey */ 0,
     /* checkSecretKey */ 0, /* publicKeyFromSecretKey */ 309},
    {60, 60, 66, 6}};

/****************************** Random source ******************************/

/* Answers one call, of the size the operation is known to ask for, with the
 * bytes of the vector. Any other request fails: a second call, another
 * size, or a vector whose bytes are not of that size. */
struct OneShot {
  const Buf *bytes; /* what the next call gets; nullptr: no call expected */
  size_t size;      /* the size that call must ask for */
  int calls;        /* since the last arm() */
  int refused;      /* calls that were not expected, ever */
};
static OneShot source;

static int oneShot(uint8_t *out, size_t outlen, void *context) {
  OneShot *s = static_cast<OneShot *>(context);
  s->calls++;
  if (s->bytes == nullptr || outlen != s->size ||
      s->bytes->size() != s->size) {
    s->refused++;
    return -1;
  }
  std::memcpy(out, s->bytes->data(), outlen);
  s->bytes = nullptr;
  return 0;
}

/* The next call must ask for `size` bytes and gets `bytes`. */
static void arm(const Buf *bytes, size_t size = 0) {
  source.bytes = bytes;
  source.size = size;
  source.calls = 0;
}

/********************************* Cases ***********************************/

static Buf unhex(const char *hex) {
  size_t n = std::strlen(hex) / 2;
  Buf out(n);
  for (size_t i = 0; i < n; i++) {
    unsigned byte = 0;
    if (std::sscanf(hex + 2 * i, "%2x", &byte) != 1) {
      std::fprintf(stderr, "not a hex string in a generated header\n");
      std::abort();
    }
    out[i] = static_cast<uint8_t>(byte);
  }
  return out;
}

/* One case with its byte strings decoded. */
struct Case {
  bool valid;
  bool hasPk, hasSs;
  Buf seed, pk, sk, ct, m, ss;

  explicit Case(const vector_case_t &v)
      : valid(v.valid != 0), hasPk(v.pk != nullptr), hasSs(v.ss != nullptr) {
    seed = unhex(v.seed != nullptr ? v.seed : "");
    pk = unhex(v.pk != nullptr ? v.pk : "");
    sk = unhex(v.sk != nullptr ? v.sk : "");
    ct = unhex(v.ct != nullptr ? v.ct : "");
    m = unhex(v.m != nullptr ? v.m : "");
    ss = unhex(v.ss != nullptr ? v.ss : "");
  }
};

static Call call(Counts *counts, const Api &api, Kind kind,
                 const Buf &in1 = Buf(), const Buf &in2 = Buf()) {
  counts->calls[kind]++;
  return invoke(api, kind, in1, in2);
}

/* A call that must be turned down because `input` has a wrong length. */
static void rejected(Counts *counts, const Case &c, const Call &result,
                     Input input) {
  std::string what = std::string(inputNames[input]) + " of a wrong length";
  counts->rejected[input]++;
  expect(result.ret == MLKEM_ESP32_ERR_INVALID_LENGTH,
         what + ": returns MLKEM_ESP32_ERR_INVALID_LENGTH");
  expect(result.wiped(), what + ": outputs are zero");
  expect(!c.valid, what + ": the source expects the case to fail");
}

/* generateKeypair() with a source that hands out the seed gives the key
 * pair that generateKeypairFromSeed() gave. */
static void sameKeysFromSource(Counts *counts, const Api &api, const Buf &seed,
                               const Call &fromSeed) {
  arm(&seed, 2 * MLKEM_SYMBYTES);
  Call keys = call(counts, api, KEYPAIR);
  expect(keys.ret == 0, "generateKeypair with the seed as randomness");
  expect(source.calls == 1,
         "generateKeypair asks for its randomness in one call");
  expect(keys.out1 == fromSeed.out1 && keys.out2 == fromSeed.out2,
         "generateKeypair with the seed as randomness: the same key pair");
  arm(nullptr);
}

static void keyGeneration(Counts *counts, const Api &api, const Case &c) {
  Call keys = call(counts, api, KEYPAIR_FROM_SEED, c.seed);
  expect(c.valid, "a key generation case is valid");
  expect(keys.ret == 0, "generateKeypairFromSeed");
  expect(keys.out1 == c.pk, "generateKeypairFromSeed: public key");
  expect(keys.out2 == c.sk, "generateKeypairFromSeed: secret key");
  sameKeysFromSource(counts, api, c.seed, keys);

  Call pub = call(counts, api, PUBLIC_KEY_FROM_SECRET_KEY, c.sk);
  expect(pub.ret == 0 && pub.out1 == c.pk,
         "publicKeyFromSecretKey gives the public key of the vector");
}

static void seedAndCiphertext(Counts *counts, const Api &api, const Case &c) {
  Call keys = call(counts, api, KEYPAIR_FROM_SEED, c.seed);
  if (c.seed.size() != api.seedBytes) {
    /* The vector ends here: there is no key to decapsulate with. */
    rejected(counts, c, keys, SEED);
    return;
  }
  expect(keys.ret == 0, "generateKeypairFromSeed");
  if (c.hasPk) {
    expect(keys.out1 == c.pk, "generateKeypairFromSeed: public key");
  }
  sameKeysFromSource(counts, api, c.seed, keys);

  Call dec = call(counts, api, DECAPSULATE, c.ct, keys.out2);
  if (c.ct.size() != api.ctBytes) {
    rejected(counts, c, dec, CIPHERTEXT);
  } else if (c.valid) {
    expect(dec.ret == 0, "decapsulate");
    expect(dec.out1 == c.ss, "decapsulate: shared secret");
  } else {
    expect(dec.ret != 0, "decapsulate: a case that must fail");
    expect(dec.wiped(), "decapsulate: output is zero");
  }
}

static void encapsulation(Counts *counts, const Api &api, const Case &c) {
  arm(&c.m, MLKEM_SYMBYTES);
  Call enc = call(counts, api, ENCAPSULATE, c.pk);
  if (c.pk.size() != api.pkBytes) {
    rejected(counts, c, enc, PUBLIC_KEY);
    expect(source.calls == 0,
           "public key of a wrong length: no randomness asked for");
  } else if (c.valid) {
    expect(enc.ret == 0, "encapsulate");
    expect(source.calls == 1,
           "encapsulate asks for its randomness in one call");
    expect(enc.out1 == c.ct, "encapsulate: ciphertext");
    expect(enc.out2 == c.ss, "encapsulate: shared secret");
  } else {
    expect(enc.ret == MLK_ERR_INVALID_PK,
           "encapsulate: a public key that is not valid returns "
           "MLK_ERR_INVALID_PK");
    expect(enc.wiped(), "encapsulate: outputs are zero");
  }
  arm(nullptr);
}

static void decapsulation(Counts *counts, const Api &api, const Case &c) {
  Call dec = call(counts, api, DECAPSULATE, c.ct, c.sk);
  bool lengths = true;
  if (c.ct.size() != api.ctBytes) {
    rejected(counts, c, dec, CIPHERTEXT);
    lengths = false;
  }
  if (c.sk.size() != api.skBytes) {
    rejected(counts, c, dec, SECRET_KEY);
    lengths = false;
  }
  if (!lengths) {
    return;
  }
  if (!c.valid) {
    expect(dec.ret == MLK_ERR_INVALID_SK,
           "decapsulate: a secret key that is not valid returns "
           "MLK_ERR_INVALID_SK");
    expect(dec.wiped(), "decapsulate: output is zero");
    return;
  }
  expect(c.hasSs, "a decapsulation that must succeed has a shared secret");
  expect(dec.ret == 0, "decapsulate");
  expect(dec.out1 == c.ss, "decapsulate: shared secret");
  if (c.hasPk) {
    Call pub = call(counts, api, PUBLIC_KEY_FROM_SECRET_KEY, c.sk);
    expect(pub.ret == 0 && pub.out1 == c.pk,
           "publicKeyFromSecretKey gives the public key of the vector");
  }
}

static void keyCheck(Counts *counts, const Api &api, const Case &c,
                     bool isPublic) {
  const Buf &key = isPublic ? c.pk : c.sk;
  const std::string name = isPublic ? "checkPublicKey" : "checkSecretKey";
  Call check =
      call(counts, api, isPublic ? CHECK_PUBLIC_KEY : CHECK_SECRET_KEY, key);
  if (key.size() != (isPublic ? api.pkBytes : api.skBytes)) {
    rejected(counts, c, check, isPublic ? PUBLIC_KEY : SECRET_KEY);
  } else if (c.valid) {
    expect(check.ret == 0, name + ": a valid key");
  } else {
    expect(check.ret == (isPublic ? MLK_ERR_INVALID_PK : MLK_ERR_INVALID_SK),
           name + ": a key that is not valid returns " +
               (isPublic ? "MLK_ERR_INVALID_PK" : "MLK_ERR_INVALID_SK"));
  }
}

/******************************** Sources **********************************/

struct Vectors {
  const char *title;
  const vector_group_t *groups;
  size_t groupCount;
  const vector_case_t *cases;
  size_t caseCount;
  const Counts *expected;
};

/* The C++ classes of one parameter set. */
static const Api *apiOf(int level) {
  const Api *classes = allApis() + LEVELS;
  switch (level) {
    case 512:
      return &classes[0];
    case 768:
      return &classes[1];
    case 1024:
      return &classes[2];
    default:
      return nullptr;
  }
}

struct GroupCounts {
  size_t read, executed, omitted, failed;
};

static void same(size_t got, size_t expected, const std::string &what) {
  expect(got == expected, what + ": " + std::to_string(got) + ", expected " +
                              std::to_string(expected));
}

static void run(const Vectors &v) {
  std::printf("\n%s\n", v.title);

  Counts counts;
  std::memset(&counts, 0, sizeof counts);
  std::vector<GroupCounts> groups(v.groupCount);
  for (size_t g = 0; g < v.groupCount; g++) {
    groups[g] = GroupCounts();
  }

  for (size_t i = 0; i < v.caseCount; i++) {
    const vector_case_t &raw = v.cases[i];
    if (raw.group >= v.groupCount) {
      std::fprintf(stderr, "a case of no group in a generated header\n");
      std::abort();
    }
    const vector_group_t &group = v.groups[raw.group];
    const Api *api = apiOf(group.level);
    GroupCounts &tallied = groups[raw.group];
    tallied.read++;
    counts.cases++;
    if (group.kind == VECTOR_UNSUPPORTED || api == nullptr) {
      tallied.omitted++;
      continue;
    }

    const std::string label = std::string(group.file) + ", " + group.name +
                              ", tcId " + std::to_string(raw.id);
    tally().current = label.c_str();
    const int failedBefore = tally().failures;
    const int refusedBefore = source.refused;
    const Case c(raw);
    counts.vectors[group.kind]++;
    switch (group.kind) {
      case VECTOR_KEYGEN:
        keyGeneration(&counts, *api, c);
        break;
      case VECTOR_SEED_DECAPS:
        seedAndCiphertext(&counts, *api, c);
        break;
      case VECTOR_ENCAPS:
        encapsulation(&counts, *api, c);
        break;
      case VECTOR_DECAPS:
        decapsulation(&counts, *api, c);
        break;
      case VECTOR_CHECK_PK:
        keyCheck(&counts, *api, c, true);
        break;
      case VECTOR_CHECK_SK:
        keyCheck(&counts, *api, c, false);
        break;
      default:
        std::abort();
    }
    expect(source.refused == refusedBefore,
           "the random source got only the call it expected");
    expect(alloc_host_outstanding() == 0, "no working memory left allocated");
    tallied.executed++;
    if (tally().failures != failedBefore) {
      tallied.failed++;
    }
    tally().current = "";
  }

  /* By file and group. */
  tally().current = v.title;
  const char *file = "";
  size_t executed = 0, omitted = 0;
  for (size_t g = 0; g < v.groupCount; g++) {
    const vector_group_t &group = v.groups[g];
    const GroupCounts &tallied = groups[g];
    if (std::strcmp(file, group.file) != 0) {
      file = group.file;
      std::printf("  %s\n", file);
    }
    const bool ok = tallied.read == group.cases &&
                    tallied.executed == tallied.read &&
                    tallied.omitted == 0 && tallied.failed == 0;
    std::printf("    [%s] read %3zu  executed %3zu  omitted %zu  %s",
                ok ? "PASS" : "FAIL", tallied.read, tallied.executed,
                tallied.omitted, group.name);
    if (tallied.failed != 0) {
      std::printf(": %zu failed", tallied.failed);
    }
    if (tallied.omitted != 0) {
      std::printf(": omitted because of %s",
                  group.reason != nullptr ? group.reason
                                          : "no class for this parameter set");
    }
    std::printf("\n");
    const std::string where = std::string(group.file) + ", " + group.name;
    same(tallied.read, group.cases, where + ": cases read");
    same(tallied.executed, tallied.read, where + ": cases executed");
    same(tallied.omitted, 0, where + ": cases omitted");
    executed += tallied.executed;
    omitted += tallied.omitted;
  }

  const Counts &expected = *v.expected;
  std::printf("  cases: %zu read, %zu executed, %zu omitted (expected %zu)\n",
              counts.cases, executed, omitted, expected.cases);
  same(counts.cases, expected.cases, "cases read");
  same(executed, expected.cases, "cases executed");
  same(omitted, 0, "cases omitted");

  std::printf("  vectors by kind:\n");
  for (int k = 0; k < VECTOR_KINDS; k++) {
    std::printf("    %-36s %4zu\n", vectorKindNames[k], counts.vectors[k]);
    same(counts.vectors[k], expected.vectors[k],
         std::string("vectors, ") + vectorKindNames[k]);
  }
  std::printf("  calls to the library:\n");
  for (int k = 0; k < KINDS; k++) {
    std::printf("    %-36s %4zu\n", methodNames[k], counts.calls[k]);
    same(counts.calls[k], expected.calls[k],
         std::string("calls to ") + methodNames[k]);
  }
  std::printf("  calls turned down for the length of an input:\n");
  for (int k = 0; k < INPUTS; k++) {
    std::printf("    %-36s %4zu\n", inputNames[k], counts.rejected[k]);
    same(counts.rejected[k], expected.rejected[k],
         std::string("turned down for the length of the ") + inputNames[k]);
  }
}

int main() {
  const Vectors sources[] = {
      {ACVP_TITLE, acvp_groups, ACVP_GROUPS, acvp_cases, ACVP_CASES,
       &acvpExpected},
      {WYCHEPROOF_TITLE, wycheproof_groups, WYCHEPROOF_GROUPS,
       wycheproof_cases, WYCHEPROOF_CASES, &wycheproofExpected}};

  /* Registered for the whole run and not armed between calls: a request
   * for randomness that a vector does not account for fails. */
  mlkem_esp32_set_rng(oneShot, &source);
  arm(nullptr);
  rng_host_reset();
  alloc_host_reset(0);

  for (size_t i = 0; i < sizeof sources / sizeof sources[0]; i++) {
    run(sources[i]);
  }

  tally().current = "all vectors";
  expect(rng_host_calls() == 0, "the default random source was never used");
  expect(source.refused == 0,
         "the random source got only the calls it expected");
  mlkem_esp32_set_rng(nullptr, nullptr);

  std::printf("\n");
  return verdict();
}
