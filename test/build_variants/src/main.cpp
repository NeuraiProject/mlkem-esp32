/*
 * Regression firmware: the three parameter sets in one program, alone and
 * from two tasks at once.
 *
 * For ML-KEM-512, 768 and 1024, in this order:
 *
 *   1. one task:   the rules of the API on this board (a key pair from a
 *                  seed is always the same, the checks of valid keys, a
 *                  wrong length, an altered ciphertext), then round trips;
 *   2. two tasks:  the same, both at the same time, on different cores
 *                  where the chip has two.
 *
 * Every operation runs in a task with a stack of known size, never in
 * setup(): 8 KB in the normal build. Built with MLKEM_ESP32_USE_STACK, the
 * working memory of the library is on the stack too, and each task gets the
 * 8 KB plus the working memory of its parameter set, as mlkem-native
 * declares it (MLK_TOTAL_ALLOC_*). Each task reports the stack it never
 * used; less than 2 KB is a failure.
 *
 * A random source is registered before any task starts, as the library asks
 * for a source that several tasks will use. It counts its calls and hands
 * out the bytes of the default source; the count must be exactly two per
 * round trip, one for the key pair and one for the encapsulation.
 *
 * The verdict is repeated on the serial port (115200): "ALL TESTS PASSED"
 * or "SOME TESTS FAILED".
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <Arduino.h>
#include <atomic>
#include <bootloader_random.h>

#include <MLKEM1024.h>
#include <MLKEM512.h>
#include <MLKEM768.h>

static const unsigned ROUNDS = 20;
static const uint32_t BASE_STACK_BYTES = 8 * 1024;
static const uint32_t MIN_FREE_STACK_BYTES = 2 * 1024;

#define MAX3(a, b, c) ((a) > (b) ? ((a) > (c) ? (a) : (c)) : ((b) > (c) ? (b) : (c)))

/* The stack of a task that uses parameter set `level`. */
static uint32_t stackFor(unsigned level) {
#if defined(MLKEM_ESP32_USE_STACK)
  switch (level) {
    case 512:
      return BASE_STACK_BYTES + MAX3(MLK_TOTAL_ALLOC_512_KEYPAIR,
                                     MLK_TOTAL_ALLOC_512_ENCAPS,
                                     MLK_TOTAL_ALLOC_512_DECAPS);
    case 768:
      return BASE_STACK_BYTES + MAX3(MLK_TOTAL_ALLOC_768_KEYPAIR,
                                     MLK_TOTAL_ALLOC_768_ENCAPS,
                                     MLK_TOTAL_ALLOC_768_DECAPS);
    default:
      return BASE_STACK_BYTES + MAX3(MLK_TOTAL_ALLOC_1024_KEYPAIR,
                                     MLK_TOTAL_ALLOC_1024_ENCAPS,
                                     MLK_TOTAL_ALLOC_1024_DECAPS);
  }
#else
  (void)level;
  return BASE_STACK_BYTES;
#endif
}

/****************************** Random source ******************************/

static std::atomic<uint32_t> sourceCalls(0);

/* Called by both tasks at once: the counter is atomic, and the default
 * source can be called from several tasks. */
static int countingSource(uint8_t *out, size_t outlen, void *context) {
  static_cast<std::atomic<uint32_t> *>(context)->fetch_add(1);
  return mlkem_esp32_default_rng(out, outlen, nullptr);
}

/********************************* Workers *********************************/

struct Worker {
  unsigned level;
  unsigned index;
  volatile bool passed;
  volatile uint32_t freeStack;
  const char *volatile failure;
  /* Sized for ML-KEM-1024. Static, so that the stack figures are those of
   * the library and not of these buffers. */
  uint8_t pk[MLKEM1024::PUBLIC_KEY_SIZE];
  uint8_t sk[MLKEM1024::SECRET_KEY_SIZE];
  uint8_t ct[MLKEM1024::CIPHERTEXT_SIZE];
  uint8_t pk2[MLKEM1024::PUBLIC_KEY_SIZE];
  uint8_t sk2[MLKEM1024::SECRET_KEY_SIZE];
};

static Worker workers[2];
static SemaphoreHandle_t finished;

/* Returns NULL, or what went wrong. */
template <typename Kem>
static const char *exercise(Worker &w) {
  uint8_t seed[Kem::SEED_SIZE];
  uint8_t ss1[Kem::SHARED_SECRET_SIZE];
  uint8_t ss2[Kem::SHARED_SECRET_SIZE];

  /* A key pair from a seed: the same every time, and a valid one. */
  for (size_t i = 0; i < sizeof(seed); i++) {
    seed[i] = static_cast<uint8_t>(i + w.index);
  }
  if (Kem::generateKeypairFromSeed(w.pk, w.sk, seed, sizeof(seed)) != 0 ||
      Kem::generateKeypairFromSeed(w.pk2, w.sk2, seed, sizeof(seed)) != 0) {
    return "key pair from a seed";
  }
  if (memcmp(w.pk, w.pk2, Kem::PUBLIC_KEY_SIZE) != 0 ||
      memcmp(w.sk, w.sk2, Kem::SECRET_KEY_SIZE) != 0) {
    return "the same seed gave two different key pairs";
  }
  if (Kem::checkPublicKey(w.pk, Kem::PUBLIC_KEY_SIZE) != 0 ||
      Kem::checkSecretKey(w.sk, Kem::SECRET_KEY_SIZE) != 0) {
    return "a valid key was rejected";
  }
  if (Kem::publicKeyFromSecretKey(w.pk2, w.sk, Kem::SECRET_KEY_SIZE) != 0 ||
      memcmp(w.pk, w.pk2, Kem::PUBLIC_KEY_SIZE) != 0) {
    return "the public key inside the secret key";
  }
  if (Kem::generateKeypairFromSeed(w.pk2, w.sk2, seed, sizeof(seed) - 1) !=
      MLKEM_ESP32_ERR_INVALID_LENGTH) {
    return "a seed of the wrong length was not rejected";
  }

  for (unsigned round = 0; round < ROUNDS; round++) {
    if (Kem::generateKeypair(w.pk, w.sk) != 0) {
      return "key generation";
    }
    if (Kem::encapsulate(w.ct, ss1, w.pk, Kem::PUBLIC_KEY_SIZE) != 0) {
      return "encapsulation";
    }
    if (Kem::decapsulate(ss2, w.ct, Kem::CIPHERTEXT_SIZE, w.sk,
                         Kem::SECRET_KEY_SIZE) != 0) {
      return "decapsulation";
    }
    if (memcmp(ss1, ss2, sizeof(ss1)) != 0) {
      return "the two shared secrets differ";
    }
    /* Let the idle task run, or the task watchdog complains. */
    delay(1);
  }

  /* An altered ciphertext: no error, and another shared secret. */
  w.ct[w.index] ^= 0x01;
  if (Kem::decapsulate(ss2, w.ct, Kem::CIPHERTEXT_SIZE, w.sk,
                       Kem::SECRET_KEY_SIZE) != 0) {
    return "an altered ciphertext gave an error";
  }
  if (memcmp(ss1, ss2, sizeof(ss1)) == 0) {
    return "an altered ciphertext gave the secret of the sender";
  }
  return NULL;
}

static void workerTask(void *arg) {
  Worker *w = static_cast<Worker *>(arg);
  const char *failure;
  switch (w->level) {
    case 512:
      failure = exercise<MLKEM512>(*w);
      break;
    case 768:
      failure = exercise<MLKEM768>(*w);
      break;
    default:
      failure = exercise<MLKEM1024>(*w);
      break;
  }
  w->failure = failure;
  w->passed = failure == NULL;
  w->freeStack = uxTaskGetStackHighWaterMark(NULL);
  xSemaphoreGive(finished);
  vTaskDelete(NULL);
}

/********************************** Tests **********************************/

static int failures = 0;
static volatile bool done = false;

/* Run `count` tasks of parameter set `level` at the same time. */
static void run(unsigned level, unsigned count) {
  uint32_t stack = stackFor(level);
  uint32_t callsBefore = sourceCalls.load();
  unsigned started = 0;

  for (unsigned i = 0; i < count; i++) {
    Worker &w = workers[i];
    w.level = level;
    w.index = i;
    w.passed = false;
    w.freeStack = 0;
    w.failure = "the task did not run";
    /* One task per core, where there are two. */
    if (xTaskCreatePinnedToCore(workerTask, "mlkem-worker", stack, &w, 1, NULL,
                                i % portNUM_PROCESSORS) == pdPASS) {
      started++;
    }
  }
  for (unsigned i = 0; i < started; i++) {
    xSemaphoreTake(finished, portMAX_DELAY);
  }

  uint32_t calls = sourceCalls.load() - callsBefore;
  bool ok = started == count && calls == count * ROUNDS * 2;
#if defined(MLKEM_ESP32_ALLOC_STATS)
  /* Reset keeps outstanding requests in the new peak. All workers have
   * finished, so an unbalanced allocation counter must now be visible. */
  size_t peak = mlkem_esp32_alloc_requested_peak();
  mlkem_esp32_alloc_stats_reset();
  if (peak == 0 || mlkem_esp32_alloc_requested_peak() != 0) {
    Serial.println("  [FAIL] unbalanced allocation counters");
    ok = false;
  }
#endif
  for (unsigned i = 0; i < count; i++) {
    ok = ok && workers[i].passed &&
         workers[i].freeStack >= MIN_FREE_STACK_BYTES;
  }

  Serial.printf("[%s] ML-KEM-%u, %u task%s: %u round trips each, %u requests "
                "to the random source, stack %u bytes, never used:",
                ok ? "PASS" : "FAIL", level, count, count == 1 ? "" : "s at once",
                ROUNDS, (unsigned)calls, (unsigned)stack);
  for (unsigned i = 0; i < count; i++) {
    Serial.printf(" %u", (unsigned)workers[i].freeStack);
  }
  Serial.println();
  if (started != count) {
    Serial.println("  [FAIL] a task could not be created");
  }
  if (calls != count * ROUNDS * 2) {
    Serial.printf("  [FAIL] %u requests to the random source were expected\n",
                  count * ROUNDS * 2);
  }
  for (unsigned i = 0; i < started; i++) {
    if (!workers[i].passed) {
      Serial.printf("  [FAIL] task %u: %s\n", i, workers[i].failure);
    } else if (workers[i].freeStack < MIN_FREE_STACK_BYTES) {
      Serial.printf("  [FAIL] task %u: less than %u bytes of stack left\n", i,
                    (unsigned)MIN_FREE_STACK_BYTES);
    }
  }
  if (!ok) {
    failures++;
  }
}

static void printSummary() {
  Serial.printf("Results: %s\n",
                failures == 0 ? "ALL TESTS PASSED" : "SOME TESTS FAILED");
}

void setup() {
  /* Key generation and encapsulation draw random numbers, and the radio is
   * off: the hardware generator needs this entropy source. */
  bootloader_random_enable();

  Serial.begin(115200);
  delay(1000);
  Serial.println();
#if defined(MLKEM_ESP32_USE_STACK)
  Serial.println("ML-KEM-512, 768 and 1024, working memory on the stack");
#else
  Serial.println("ML-KEM-512, 768 and 1024, working memory on the heap");
#endif
  Serial.printf("%s, %u core%s\n", ESP.getChipModel(),
                (unsigned)portNUM_PROCESSORS, portNUM_PROCESSORS == 1 ? "" : "s");

  /* Before any task uses the library. */
  mlkem::setRandomSource(countingSource, &sourceCalls);

  finished = xSemaphoreCreateCounting(2, 0);
  if (finished == NULL) {
    Serial.println("[FAIL] could not create the semaphore");
    failures++;
  } else {
    static const unsigned levels[] = {512, 768, 1024};
    for (unsigned level : levels) {
      run(level, 1);
      run(level, 2);
    }
  }

  bootloader_random_disable();
  printSummary();
  done = true;
}

void loop() {
  /* Repeat the verdict, so that it can be read whenever the monitor is
   * opened. */
  delay(5000);
  if (done) {
    printSummary();
  }
}
