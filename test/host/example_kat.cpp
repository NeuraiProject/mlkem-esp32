/*
 * The self-test of the sketch examples/mlkem_test_vectors, on a PC.
 *
 * This program is built from the files of the sketch as they are: kat.cpp,
 * acvp.cpp, test_random.cpp and the two generated headers. What is tested
 * here is what runs on the board, except the sketch file itself, which
 * computes the SHA-256 and prints.
 *
 *   known-answer test  The text kat::run() hands to its output function
 *                      must be the output of mlkem-native's gen_KAT.c,
 *                      built unmodified in block A: byte by byte, with
 *                      nothing missing and nothing after it, for the three
 *                      parameter sets. And the SHA-256 the sketch compares
 *                      its own with must be the SHA-256 of that output.
 *
 *   NIST ACVP cases    Every case of the sketch's header runs and passes;
 *                      their number is the one written below for the pinned
 *                      revision.
 *
 *   random source      Both routines make the library take its randomness
 *                      from a test source. When they return, the default
 *                      source must be back: the next encapsulation takes
 *                      its 32 bytes from the default source, in one
 *                      request, and the test source is not asked. That two
 *                      encapsulations give different results would not show
 *                      it. Checked after a normal run and after runs that
 *                      end half way: the output function stops the test,
 *                      the test source fails, an allocation fails.
 *
 *   example_kat <kat512> <kat768> <kat1024> <sha512> <sha768> <sha1024>
 *
 * The first three name the files with the output of gen_KAT.c, the other
 * three are the SHA-256 of those files in hexadecimal.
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

#include "acvp.h"
#include "kat.h"
#include "test_random.h"

static const size_t NONE = static_cast<size_t>(-1);

/* The sketch's header for the pinned revision of the NIST files: from each
 * of the 30 groups, one case of each outcome. */
enum {
  ACVP_SUBSET_CASES = 51,
  ACVP_SOURCE_CASES = 501,
  ACVP_SUBSET_ENCAPSULATIONS = 6
};

/**************************** Random source ********************************/

/*
 * The next encapsulation must reach the default source, with one request of
 * 32 bytes, and the test source must get none.
 */
static void defaultSourceIsBack(const std::string &when) {
  static uint8_t pk[MLKEM768::PUBLIC_KEY_SIZE];
  static uint8_t sk[MLKEM768::SECRET_KEY_SIZE];
  static uint8_t ct[MLKEM768::CIPHERTEXT_SIZE];
  uint8_t ss[MLKEM768::SHARED_SECRET_SIZE];
  uint8_t seed[MLKEM768::SEED_SIZE];
  for (size_t i = 0; i < sizeof(seed); i++) {
    seed[i] = static_cast<uint8_t>(i);
  }
  alloc_host_reset(0);
  expect(MLKEM768::generateKeypairFromSeed(pk, sk, seed, sizeof(seed)) == 0,
         when + ": a key pair for the check");

  rng_host_reset();
  unsigned long before = testrandom::requests();
  int ret = MLKEM768::encapsulate(ct, ss, pk, sizeof(pk));
  expect(ret == 0, when + ": the next encapsulation works");
  expect(rng_host_calls() == 1 && rng_host_bytes() == 32,
         describe(when + ": it takes 32 bytes from the default source in one "
                         "request",
                  "requests", rng_host_calls()));
  expect(testrandom::requests() == before,
         when + ": the test source is not asked");
}

/************************** Known-answer test ******************************/

/* Where the text of the KAT goes: compared with the output of gen_KAT.c as
 * it arrives. */
struct Sink {
  const std::vector<uint8_t> *reference;
  size_t received;
  size_t firstDifference; /* NONE: none so far */
  size_t stopAt;          /* refuse the piece that would pass this many
                             bytes; NONE: never */
  size_t largestPiece;
};

enum { STOP = 7 };

static int sinkOutput(const uint8_t *text, size_t len, void *context) {
  Sink *sink = static_cast<Sink *>(context);
  if (sink->stopAt != NONE && sink->received + len > sink->stopAt) {
    return STOP;
  }
  for (size_t i = 0; i < len && sink->firstDifference == NONE; i++) {
    size_t at = sink->received + i;
    if (at >= sink->reference->size() || (*sink->reference)[at] != text[i]) {
      sink->firstDifference = at;
    }
  }
  sink->received += len;
  if (len > sink->largestPiece) {
    sink->largestPiece = len;
  }
  return 0;
}

static Sink newSink(const std::vector<uint8_t> &reference, size_t stopAt) {
  Sink sink = {&reference, 0, NONE, stopAt, 0};
  return sink;
}

static bool readFile(const char *path, std::vector<uint8_t> *out) {
  std::FILE *file = std::fopen(path, "rb");
  if (file == nullptr) {
    return false;
  }
  uint8_t block[65536];
  size_t got;
  while ((got = std::fread(block, 1, sizeof(block), file)) > 0) {
    out->insert(out->end(), block, block + got);
  }
  bool ok = std::ferror(file) == 0;
  std::fclose(file);
  return ok;
}

static std::string hex(const uint8_t *data, size_t len) {
  static const char digits[] = "0123456789abcdef";
  std::string out;
  for (size_t i = 0; i < len; i++) {
    out += digits[data[i] >> 4];
    out += digits[data[i] & 0x0F];
  }
  return out;
}

/* What the text of one parameter set is made of. */
struct Shape {
  size_t pkLine, skLine, ctLine, ssLine;
  size_t iteration() const { return pkLine + skLine + ctLine + ssLine; }
};

template <typename Kem> static Shape shapeOf() {
  /* "xx = ", two characters per byte, a line feed. */
  Shape shape = {6 + 2 * Kem::PUBLIC_KEY_SIZE, 6 + 2 * Kem::SECRET_KEY_SIZE,
                 6 + 2 * Kem::CIPHERTEXT_SIZE,
                 6 + 2 * Kem::SHARED_SECRET_SIZE};
  return shape;
}

/* The checks every run that ended early has in common: what came out is
 * the beginning of the right text, and nothing is left allocated. */
static void stoppedCleanly(const kat::Result &result, const Sink &sink,
                           const std::string &what) {
  expect(result.bytes == sink.received,
         what + ": the result counts the bytes handed out");
  expect(sink.firstDifference == NONE,
         what + ": what came out before is the beginning of the right text");
  expect(alloc_host_outstanding() == 0, what + ": nothing is left allocated");
}

static void knownAnswerTest(unsigned level, const Shape &shape,
                            const char *path, const char *sha256) {
  static char name[64];
  std::snprintf(name, sizeof(name), "ML-KEM-%u, known-answer test", level);
  tally().current = name;
  int checksBefore = tally().checks, failuresBefore = tally().failures;

  std::vector<uint8_t> reference;
  if (!expect(readFile(path, &reference) && !reference.empty(),
              std::string("the output of gen_KAT.c can be read: ") + path)) {
    return;
  }
  const size_t iterations = kat::iterations();
  expect(reference.size() == iterations * shape.iteration(),
         "the output of gen_KAT.c has the length this test expects");

  /* A normal run. */
  alloc_host_reset(0);
  rng_host_reset();
  unsigned long requests = testrandom::requests();
  Sink sink = newSink(reference, NONE);
  kat::Result result = kat::run(level, sinkOutput, &sink);
  int allocations = alloc_host_calls();

  expect(result.status == kat::PASSED,
         std::string("the routine passes: ") + kat::statusText(result.status));
  expect(sink.firstDifference == NONE,
         describe("the text is the output of gen_KAT.c, byte by byte",
                  "first difference at byte",
                  static_cast<long>(sink.firstDifference)));
  expect(sink.received == reference.size(),
         describe("the text ends where the output of gen_KAT.c ends", "bytes",
                  static_cast<long>(sink.received)));
  expect(result.bytes == sink.received && result.iteration == iterations - 1,
         "the result counts the bytes and the iterations");
  expect(kat::textBytes(level) == reference.size(),
         "the length the routine expects is the length of that output");
  expect(sink.largestPiece > 0 && sink.largestPiece <= 64,
         describe("the text comes in pieces of at most 64 bytes", "largest",
                  static_cast<long>(sink.largestPiece)));
  expect(testrandom::requests() - requests == iterations,
         "the test source is asked once per iteration");
  expect(rng_host_calls() == 0, "the default source is not asked");
  expect(alloc_host_outstanding() == 0, "nothing is left allocated");
  const uint8_t *expected = kat::sha256(level);
  expect(expected != nullptr && hex(expected, 32) == sha256,
         "the SHA-256 the sketch compares with is the SHA-256 of that output");
  defaultSourceIsBack("after a normal run");

  /* The output function stops the test. */
  const size_t total = reference.size();
  const size_t stops[] = {0,
                          1,
                          5,
                          6,
                          70,
                          shape.pkLine - 1,
                          shape.pkLine,
                          shape.pkLine + shape.skLine + 3,
                          shape.iteration() - 1,
                          shape.iteration(),
                          (iterations / 2) * shape.iteration() + 7,
                          total - shape.ssLine,
                          total - 1};
  for (size_t stop : stops) {
    std::string what = "output stopped at byte " + std::to_string(stop);
    alloc_host_reset(0);
    sink = newSink(reference, stop);
    result = kat::run(level, sinkOutput, &sink);
    expect(result.status == kat::OUTPUT_STOPPED && result.code == STOP,
           what + ": the routine reports it, with the value returned");
    expect(result.iteration == stop / shape.iteration(),
           what + ": in the iteration that byte belongs to");
    expect(sink.received <= stop && sink.received + 64 > stop,
           what + ": it stops at that piece");
    stoppedCleanly(result, sink, what);
    defaultSourceIsBack(what);
  }

  /* The test source fails. */
  const unsigned long refusals[] = {1, 2, iterations / 2, iterations};
  for (unsigned long refused : refusals) {
    std::string what =
        "test source failing at request " + std::to_string(refused);
    alloc_host_reset(0);
    sink = newSink(reference, NONE);
    testrandom::refuseRequest(refused);
    result = kat::run(level, sinkOutput, &sink);
    expect(result.status == kat::ENCAPSULATE_FAILED &&
               result.code == MLK_ERR_RNG_FAIL,
           what + ": the encapsulation fails with MLK_ERR_RNG_FAIL");
    expect(result.iteration == refused - 1 &&
               sink.received == (refused - 1) * shape.iteration() +
                                    shape.pkLine + shape.skLine,
           what + ": in the iteration of that request, after its keys");
    stoppedCleanly(result, sink, what);
    defaultSourceIsBack(what);
  }

  /* An allocation fails. With the working memory on the stack the library
   * allocates nothing, and there is nothing to make fail. */
  int failed = 0;
  if (allocations > 0) {
    std::vector<int> calls;
    for (int n = 1; n <= allocations / static_cast<int>(iterations); n++) {
      calls.push_back(n); /* each allocation of the first iteration */
    }
    calls.push_back(allocations / 2);
    calls.push_back(allocations);
    for (int n : calls) {
      std::string what = "allocation " + std::to_string(n) + " failing";
      alloc_host_reset(n);
      sink = newSink(reference, NONE);
      result = kat::run(level, sinkOutput, &sink);
      expect((result.status == kat::KEYGEN_FAILED ||
              result.status == kat::ENCAPSULATE_FAILED ||
              result.status == kat::DECAPSULATE_FAILED) &&
                 result.code == MLK_ERR_OUT_OF_MEMORY,
             what + ": an operation fails with MLK_ERR_OUT_OF_MEMORY");
      stoppedCleanly(result, sink, what);
      defaultSourceIsBack(what);
      failed++;
    }
  }

  bool ok = tally().failures == failuresBefore;
  std::printf("  [%s] %s: %zu bytes, the same as gen_KAT.c; default source "
              "back after %zu stops of the output, %zu failures of the test "
              "source and %d of %d allocations made to fail (%d checks)\n",
              ok ? "PASS" : "FAIL", name, sink.reference->size(),
              sizeof(stops) / sizeof(stops[0]),
              sizeof(refusals) / sizeof(refusals[0]), failed, allocations,
              tally().checks - checksBefore);
}

/**************************** NIST ACVP cases ******************************/

struct CaseLog {
  unsigned reports, failures;
  std::string failureTexts;
};

static void logCase(const char *file, const char *group, unsigned tcId,
                    const char *failure, void *context) {
  CaseLog *log = static_cast<CaseLog *>(context);
  log->reports++;
  if (failure != nullptr) {
    log->failures++;
    log->failureTexts += std::string("\n      ") + file + ", " + group +
                         ", tcId " + std::to_string(tcId) + ": " + failure;
  }
}

static void acvpCases() {
  tally().current = "NIST ACVP cases of the sketch";
  int checksBefore = tally().checks, failuresBefore = tally().failures;

  /* A normal run. */
  alloc_host_reset(0);
  rng_host_reset();
  unsigned long requests = testrandom::requests();
  CaseLog log = {0, 0, ""};
  acvp::Totals totals = acvp::run(logCase, &log);
  int allocations = alloc_host_calls();

  expect(totals.failed == 0 && log.failures == 0,
         "every case passes" + log.failureTexts);
  expect(totals.cases == ACVP_SUBSET_CASES && totals.passed == totals.cases &&
             totals.omitted == 0 && log.reports == totals.cases,
         describe("the cases expected for the pinned revision run, and none "
                  "is omitted",
                  "cases", totals.cases));
  expect(totals.sourceCases == ACVP_SOURCE_CASES,
         describe("they are taken from the cases expected", "cases in the "
                  "NIST files",
                  totals.sourceCases));
  expect(testrandom::requests() - requests == ACVP_SUBSET_ENCAPSULATIONS,
         "the test source is asked once per encapsulation");
  expect(rng_host_calls() == 0, "the default source is not asked");
  expect(alloc_host_outstanding() == 0, "nothing is left allocated");
  expect(acvp::run(nullptr, nullptr).passed == totals.cases,
         "the same without a report function");
  defaultSourceIsBack("after a normal run");

  /* The test source fails: one encapsulation case fails, the rest go on. */
  for (unsigned long refused = 1; refused <= ACVP_SUBSET_ENCAPSULATIONS;
       refused++) {
    std::string what =
        "test source failing at request " + std::to_string(refused);
    alloc_host_reset(0);
    log = {0, 0, ""};
    testrandom::refuseRequest(refused);
    totals = acvp::run(logCase, &log);
    expect(totals.failed == 1 && totals.passed == totals.cases - 1 &&
               log.failures == 1 &&
               log.failureTexts.find("encapsulation failed") !=
                   std::string::npos,
           what + ": that encapsulation fails and nothing else");
    expect(alloc_host_outstanding() == 0, what + ": nothing is left allocated");
    defaultSourceIsBack(what);
  }

  /* An allocation fails, each of them in turn: the case it belongs to
   * fails and the rest go on. That includes the checks of invalid keys,
   * where a check that fails for lack of memory must not count as a key
   * rejected. */
  int failed = 0;
  if (allocations > 0) {
    for (int n = 1; n <= allocations; n++) {
      std::string what = "allocation " + std::to_string(n) + " failing";
      alloc_host_reset(n);
      log = {0, 0, ""};
      totals = acvp::run(logCase, &log);
      expect(totals.failed == 1 && totals.passed == totals.cases - 1 &&
                 log.failures == 1,
             what + ": one case fails and nothing else" + log.failureTexts);
      expect(alloc_host_outstanding() == 0,
             what + ": nothing is left allocated");
      defaultSourceIsBack(what);
      failed++;
    }
  }

  bool ok = tally().failures == failuresBefore;
  std::printf("  [%s] %s: %d cases of the %d of the NIST files, all passed; "
              "default source back after %d failures of the test source and "
              "%d of %d allocations made to fail (%d checks)\n",
              ok ? "PASS" : "FAIL", tally().current,
              static_cast<int>(ACVP_SUBSET_CASES),
              static_cast<int>(ACVP_SOURCE_CASES),
              static_cast<int>(ACVP_SUBSET_ENCAPSULATIONS), failed,
              allocations, tally().checks - checksBefore);
}

int main(int argc, char **argv) {
  if (argc != 7) {
    std::fprintf(stderr,
                 "usage: %s <kat512> <kat768> <kat1024> <sha512> <sha768> "
                 "<sha1024>\n",
                 argv[0]);
    return 2;
  }
  std::printf("%s\n", acvp::title());
  knownAnswerTest(512, shapeOf<MLKEM512>(), argv[1], argv[4]);
  knownAnswerTest(768, shapeOf<MLKEM768>(), argv[2], argv[5]);
  knownAnswerTest(1024, shapeOf<MLKEM1024>(), argv[3], argv[6]);
  acvpCases();

  tally().current = "unknown parameter set";
  kat::Result result = kat::run(256, sinkOutput, nullptr);
  expect(result.status == kat::UNKNOWN_PARAMETER_SET && result.bytes == 0 &&
             kat::textBytes(256) == 0 && kat::sha256(256) == nullptr,
         "it is refused, and has no text and no SHA-256");
  return verdict();
}
