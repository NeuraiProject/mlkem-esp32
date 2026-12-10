/*
 * mlkem-esp32 and mldsa-esp32 in one firmware: a key exchange in which the
 * public key of ML-KEM is signed with ML-DSA.
 *
 *   1. The receiver has an ML-DSA-44 key pair, its identity, and makes an
 *      ML-KEM-768 key pair. It signs the ML-KEM public key.
 *   2. The sender checks the signature, and only then encapsulates to the
 *      ML-KEM public key.
 *   3. The receiver decapsulates: both sides have the same secret.
 *   4. An ML-KEM public key that was replaced on the way does not pass the
 *      signature check.
 *
 * Each library has a random source registered, which counts its calls: key
 * generation and encapsulation of ML-KEM must draw from the first one only,
 * and ML-DSA from the second one only.
 *
 * The verdict is repeated on the serial port (115200): "ALL TESTS PASSED"
 * or "SOME TESTS FAILED".
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <Arduino.h>
#include <bootloader_random.h>
#include <esp_random.h>

#include <MLDSA44.h>
#include <MLKEM768.h>

/* ML-DSA-44 signs with about 3 KB of stack, and both libraries take their
 * working memory from the heap. */
static const uint32_t TASK_STACK_BYTES = 16 * 1024;

static uint8_t identityPk[MLDSA44::PUBLIC_KEY_SIZE];
static uint8_t identitySk[MLDSA44::SECRET_KEY_SIZE];
static uint8_t signature[MLDSA44::SIGNATURE_SIZE];

static uint8_t kemPk[MLKEM768::PUBLIC_KEY_SIZE];
static uint8_t kemSk[MLKEM768::SECRET_KEY_SIZE];
static uint8_t kemCt[MLKEM768::CIPHERTEXT_SIZE];

static unsigned kemSourceCalls = 0;
static unsigned dsaSourceCalls = 0;

static int failures = 0;
static volatile bool finished = false;

/* One counter per library; the bytes come from the hardware generator. */
static int countingSource(uint8_t *out, size_t outlen, void *context) {
  (*static_cast<unsigned *>(context))++;
  esp_fill_random(out, outlen);
  return 0;
}

static void check(bool ok, const char *what) {
  Serial.printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
  if (!ok) {
    failures++;
  }
}

static void printSummary() {
  Serial.printf("Results: %s\n",
                failures == 0 ? "ALL TESTS PASSED" : "SOME TESTS FAILED");
}

static void testTask(void *) {
  uint8_t senderSecret[MLKEM768::SHARED_SECRET_SIZE];
  uint8_t receiverSecret[MLKEM768::SHARED_SECRET_SIZE];
  size_t signatureLen = 0;

  Serial.println();
  Serial.println("ML-KEM-768 (mlkem-esp32) and ML-DSA-44 (mldsa-esp32) together");

  /* 1. The receiver: identity, ML-KEM key pair, signature over its public
   * key. */
  check(MLDSA44::generateKeypair(identityPk, identitySk) == 0,
        "ML-DSA-44: key pair of the receiver's identity");
  check(dsaSourceCalls > 0 && kemSourceCalls == 0,
        "ML-DSA drew from its own random source, and not from ML-KEM's");
  unsigned dsaCallsBefore = dsaSourceCalls;

  check(MLKEM768::generateKeypair(kemPk, kemSk) == 0, "ML-KEM-768: key pair");
  check(kemSourceCalls == 1 && dsaSourceCalls == dsaCallsBefore,
        "ML-KEM drew once from its own random source, and not from ML-DSA's");

  check(MLDSA44::sign(signature, &signatureLen, kemPk, sizeof(kemPk),
                      identitySk) == 0,
        "ML-DSA-44: the receiver signs its ML-KEM public key");

  /* 2. The sender: check the signature, then encapsulate. */
  check(MLDSA44::verify(signature, signatureLen, kemPk, sizeof(kemPk),
                        identityPk) == 0,
        "ML-DSA-44: the sender verifies the signature");
  dsaCallsBefore = dsaSourceCalls;
  check(MLKEM768::encapsulate(kemCt, senderSecret, kemPk, sizeof(kemPk)) == 0,
        "ML-KEM-768: the sender encapsulates");
  check(kemSourceCalls == 2 && dsaSourceCalls == dsaCallsBefore,
        "the encapsulation drew once from ML-KEM's random source");

  /* 3. The receiver: decapsulate. */
  check(MLKEM768::decapsulate(receiverSecret, kemCt, sizeof(kemCt), kemSk,
                              sizeof(kemSk)) == 0 &&
            memcmp(senderSecret, receiverSecret, sizeof(senderSecret)) == 0,
        "ML-KEM-768: the receiver decapsulates the same shared secret");

  /* 4. A public key replaced on the way. */
  kemPk[0] ^= 0x01;
  check(MLDSA44::verify(signature, signatureLen, kemPk, sizeof(kemPk),
                        identityPk) != 0,
        "ML-DSA-44: an altered ML-KEM public key does not pass the check");
  kemPk[0] ^= 0x01;

  MLDSA44::secureZero(identitySk, sizeof(identitySk));
  MLKEM768::secureZero(kemSk, sizeof(kemSk));
  MLKEM768::secureZero(senderSecret, sizeof(senderSecret));
  MLKEM768::secureZero(receiverSecret, sizeof(receiverSecret));

  bootloader_random_disable();
  Serial.printf("Stack of the test task: %u bytes, at least %u never used\n",
                (unsigned)TASK_STACK_BYTES,
                (unsigned)uxTaskGetStackHighWaterMark(NULL));
  printSummary();
  finished = true;
  vTaskDelete(NULL);
}

void setup() {
  /* Both libraries draw random numbers, and the radio is off: the hardware
   * generator needs this entropy source. */
  bootloader_random_enable();

  Serial.begin(115200);
  delay(1000);

  /* Before any task uses the libraries. */
  mlkem::setRandomSource(countingSource, &kemSourceCalls);
  mldsa::setRandomSource(countingSource, &dsaSourceCalls);

  /* On the processor core this runs on: see examples/mlkem_test_vectors. */
  if (xTaskCreatePinnedToCore(testTask, "coexist", TASK_STACK_BYTES, NULL, 1,
                              NULL, xPortGetCoreID()) != pdPASS) {
    Serial.println("[FAIL] could not create the test task");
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
