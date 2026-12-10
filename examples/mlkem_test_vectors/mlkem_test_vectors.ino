/*
 * ML-KEM self-test on the board
 *
 * Checks that this build of the library, on this chip, computes ML-KEM-512,
 * ML-KEM-768 and ML-KEM-1024 correctly. It runs:
 *
 *   1. mlkem-native's known-answer test (KAT) for each parameter set: 100
 *      key generations, encapsulations and decapsulations with fixed
 *      randomness. Every key, ciphertext and shared secret goes into a
 *      SHA-256, which must be the one mlkem-native publishes. See kat.h.
 *
 *   2. Test cases of the NIST ACVP server: key generation, encapsulation,
 *      decapsulation of valid and of rejected ciphertexts, and checks of
 *      valid and invalid keys. See acvp.h.
 *
 *   3. That the library is back on its default random source afterwards:
 *      the two tests above make it use a source that returns the bytes of
 *      the test vectors, which must not stay registered.
 *
 * The result is repeated every few seconds on the serial port (115200):
 * "ALL TESTS PASSED" or "SOME TESTS FAILED".
 *
 * Passing is evidence that the build computes ML-KEM correctly. It is not a
 * FIPS 203 validation.
 *
 * kat_data.h and acvp_vectors.h are generated: see the top of each one.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <Arduino.h>
#include <bootloader_random.h>
#include <mbedtls/md.h>

#include <MLKEM512.h>

#include "acvp.h"
#include "kat.h"
#include "test_random.h"

/*
 * The tests run in a task of their own, so that its stack has a known size.
 * The library takes its working memory from the heap and the keys under
 * test are in static buffers, so 8 KB are enough. Built with
 * -DMLKEM_ESP32_USE_STACK, the working memory is on the stack too: up to
 * 20.7 KB more for ML-KEM-1024.
 */
#if defined(MLKEM_ESP32_USE_STACK)
static const uint32_t TASK_STACK_BYTES = 32 * 1024;
#else
static const uint32_t TASK_STACK_BYTES = 8 * 1024;
#endif

static unsigned failures = 0;
static volatile bool finished = false;

/* A task that computes for seconds without a pause keeps the idle task from
 * running, and the task watchdog complains. Pause for a tick now and then. */
static void pauseNowAndThen() {
  static unsigned long last = 0;
  if (millis() - last >= 200) {
    delay(1);
    last = millis();
  }
}

static void printHex(const uint8_t *data, size_t len) {
  for (size_t i = 0; i < len; i++) {
    Serial.printf("%02x", data[i]);
  }
}

/************************** 1. Known-answer test ***************************/

/* The output function of the KAT: feeds the text to a SHA-256. */
static int hashText(const uint8_t *text, size_t len, void *context) {
  pauseNowAndThen();
  return mbedtls_md_update(static_cast<mbedtls_md_context_t *>(context), text,
                           len);
}

static void knownAnswerTest(unsigned parameterSet) {
  uint8_t digest[32] = {0};
  mbedtls_md_context_t sha;
  mbedtls_md_init(&sha);
  bool hashed =
      mbedtls_md_setup(&sha, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 0) == 0 &&
      mbedtls_md_starts(&sha) == 0;

  unsigned long start = millis();
  kat::Result result = {kat::OUTPUT_STOPPED, 0, 0, 0};
  if (hashed) {
    result = kat::run(parameterSet, hashText, &sha);
    hashed = mbedtls_md_finish(&sha, digest) == 0;
  }
  mbedtls_md_free(&sha);
  unsigned long elapsed = millis() - start;

  const uint8_t *expected = kat::sha256(parameterSet);
  bool ok = hashed && result.status == kat::PASSED && expected != NULL &&
            memcmp(digest, expected, sizeof(digest)) == 0;

  Serial.printf("ML-KEM-%u KAT: %s, %u bytes in %lu ms\n", parameterSet,
                ok ? "PASS" : "FAIL", (unsigned)result.bytes, elapsed);
  Serial.print("  sha256   ");
  printHex(digest, sizeof(digest));
  Serial.println();
  if (!ok) {
    failures++;
    if (expected != NULL) {
      Serial.print("  expected ");
      printHex(expected, sizeof(digest));
      Serial.println();
    }
    if (!hashed) {
      Serial.println("  [FAIL] the SHA-256 could not be computed");
    } else if (result.status != kat::PASSED) {
      Serial.printf("  [FAIL] %s (iteration %u, code %d)\n",
                    kat::statusText(result.status), result.iteration,
                    result.code);
    } else {
      Serial.println("  [FAIL] the SHA-256 is not the one mlkem-native publishes");
    }
  }
}

/************************** 2. NIST ACVP cases *****************************/

static void reportCase(const char *file, const char *group, unsigned tcId,
                       const char *failure, void *) {
  pauseNowAndThen();
  if (failure != NULL) {
    Serial.printf("  [FAIL] %s, %s, tcId %u: %s\n", file, group, tcId, failure);
  }
}

static void acvpCases() {
  Serial.println(acvp::title());
  unsigned long start = millis();
  acvp::Totals totals = acvp::run(reportCase, NULL);
  bool ok = totals.failed == 0 && totals.omitted == 0 &&
            totals.passed == totals.cases && totals.cases > 0;
  Serial.printf("NIST ACVP: %s, %u cases: %u passed, %u failed, %u omitted, "
                "in %lu ms\n",
                ok ? "PASS" : "FAIL", totals.cases, totals.passed,
                totals.failed, totals.omitted, millis() - start);
  if (!ok) {
    failures++;
  }
}

/******************** 3. Back on the default source ************************/

/* One round trip with randomness of the library's own. It must work, and
 * the test source must not be asked for anything. */
static void defaultSourceIsBack() {
  static uint8_t pk[MLKEM512::PUBLIC_KEY_SIZE];
  static uint8_t sk[MLKEM512::SECRET_KEY_SIZE];
  static uint8_t ct[MLKEM512::CIPHERTEXT_SIZE];
  uint8_t ss1[MLKEM512::SHARED_SECRET_SIZE];
  uint8_t ss2[MLKEM512::SHARED_SECRET_SIZE];

  unsigned long before = testrandom::requests();
  bool worked = MLKEM512::generateKeypair(pk, sk) == 0 &&
                MLKEM512::encapsulate(ct, ss1, pk, sizeof(pk)) == 0 &&
                MLKEM512::decapsulate(ss2, ct, sizeof(ct), sk, sizeof(sk)) == 0 &&
                memcmp(ss1, ss2, sizeof(ss1)) == 0;
  bool untouched = testrandom::requests() == before;
  MLKEM512::secureZero(sk, sizeof(sk));
  MLKEM512::secureZero(ss1, sizeof(ss1));
  MLKEM512::secureZero(ss2, sizeof(ss2));

  bool ok = worked && untouched;
  Serial.printf("Default random source restored: %s\n", ok ? "PASS" : "FAIL");
  if (!worked) {
    Serial.println("  [FAIL] a round trip with the default source did not work");
  }
  if (!untouched) {
    Serial.println("  [FAIL] the test source is still registered");
  }
  if (!ok) {
    failures++;
  }
}

/********************************* Sketch **********************************/

static void printSummary() {
  Serial.printf("Results: %s\n",
                failures == 0 ? "ALL TESTS PASSED" : "SOME TESTS FAILED");
}

static void testTask(void *) {
  Serial.println();
  Serial.println("ML-KEM self-test");
#if defined(MLKEM_ESP32_USE_STACK)
  Serial.println("Working memory on the stack (MLKEM_ESP32_USE_STACK)");
#endif
  knownAnswerTest(512);
  knownAnswerTest(768);
  knownAnswerTest(1024);
  acvpCases();
  defaultSourceIsBack();

  /* The entropy source is only needed while random numbers are drawn. */
  bootloader_random_disable();

  Serial.printf("Stack of the test task: %u bytes, at least %u never used\n",
                (unsigned)TASK_STACK_BYTES,
                (unsigned)uxTaskGetStackHighWaterMark(NULL));
  printSummary();
  finished = true;
  vTaskDelete(NULL);
}

void setup() {
  /* Step 3 draws real random numbers. With Wi-Fi and Bluetooth off, the
   * hardware generator needs this entropy source to be on: see the
   * mlkem_random_source example. */
  bootloader_random_enable();

  Serial.begin(115200);
  delay(1000);
  /* On the processor core this sketch runs on. A task on the other core of
   * a chip with two loses part of what it prints when Serial is the USB
   * port of the chip and the Arduino core is 2.0.x. */
  if (xTaskCreatePinnedToCore(testTask, "mlkem-test", TASK_STACK_BYTES, NULL, 1,
                              NULL, xPortGetCoreID()) != pdPASS) {
    Serial.println("ERROR: could not create the test task");
    failures++;
    finished = true;
  }
}

void loop() {
  /* Repeat the verdict, so that it can be read whenever the monitor is
   * opened. */
  delay(5000);
  if (finished) {
    printSummary();
  }
}
