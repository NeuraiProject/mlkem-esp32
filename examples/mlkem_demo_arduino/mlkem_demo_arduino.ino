/*
 * ML-KEM-768 demo for ESP32
 *
 * Key generation, encapsulation and decapsulation with their times and the
 * memory they use, and what the library does with input that is wrong:
 *
 *   - a ciphertext that was altered: no error, and a shared secret that is
 *     not the sender's (ML-KEM rejects implicitly);
 *   - a public key that is not valid: an error;
 *   - a secret key that is damaged: an error;
 *   - an input of the wrong length: an error, before anything is computed.
 *
 * After an error, the outputs of the call are zero.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <Arduino.h>
#include <bootloader_random.h>

#include <MLKEM768.h>

/* The demo runs in a task of its own, to show the stack it needs. The
 * library takes its working memory from the heap and the buffers below are
 * static, so the task needs little stack. */
static const uint32_t TASK_STACK_BYTES = 8 * 1024;

static uint8_t pk[MLKEM768::PUBLIC_KEY_SIZE];
static uint8_t sk[MLKEM768::SECRET_KEY_SIZE];
static uint8_t ct[MLKEM768::CIPHERTEXT_SIZE];
static uint8_t senderSecret[MLKEM768::SHARED_SECRET_SIZE];
static uint8_t receiverSecret[MLKEM768::SHARED_SECRET_SIZE];

static void printHex(const char *label, const uint8_t *data, size_t len) {
  Serial.printf("%s (%u bytes): ", label, (unsigned)len);
  for (size_t i = 0; i < len && i < 32; i++) {
    Serial.printf("%02X", data[i]);
  }
  if (len > 32) {
    Serial.print("...");
  }
  Serial.println();
}

static void printMemInfo(const char *phase) {
  Serial.printf("[%s] Free heap: %u bytes, lowest so far: %u bytes\n", phase,
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMinFreeHeap());
}

static bool allZero(const uint8_t *data, size_t len) {
  uint8_t any = 0;
  for (size_t i = 0; i < len; i++) {
    any |= data[i];
  }
  return any == 0;
}

static const char *errorName(int code) {
  switch (code) {
    case 0:
      return "success";
    case MLK_ERR_INVALID_PK:
      return "MLK_ERR_INVALID_PK";
    case MLK_ERR_INVALID_SK:
      return "MLK_ERR_INVALID_SK";
    case MLK_ERR_OUT_OF_MEMORY:
      return "MLK_ERR_OUT_OF_MEMORY";
    case MLK_ERR_RNG_FAIL:
      return "MLK_ERR_RNG_FAIL";
    case MLKEM_ESP32_ERR_INVALID_LENGTH:
      return "MLKEM_ESP32_ERR_INVALID_LENGTH";
    default:
      return "another error";
  }
}

static void demoTask(void *) {
  Serial.println();
  Serial.println("========================================");
  Serial.println("  ML-KEM-768 (FIPS 203) demo for ESP32");
  Serial.println("========================================");
  Serial.printf("Sizes: public key %u, secret key %u, ciphertext %u, "
                "shared secret %u bytes\n",
                (unsigned)MLKEM768::PUBLIC_KEY_SIZE,
                (unsigned)MLKEM768::SECRET_KEY_SIZE,
                (unsigned)MLKEM768::CIPHERTEXT_SIZE,
                (unsigned)MLKEM768::SHARED_SECRET_SIZE);
  Serial.printf("Working memory the library asks for: key generation %u, "
                "encapsulation %u, decapsulation %u bytes\n",
                (unsigned)MLK_TOTAL_ALLOC_768_KEYPAIR,
                (unsigned)MLK_TOTAL_ALLOC_768_ENCAPS,
                (unsigned)MLK_TOTAL_ALLOC_768_DECAPS);
  printMemInfo("Start");

  // --- 1. Key generation ---
  Serial.println("\n--- Key generation ---");
  unsigned long start = micros();
  int ret = MLKEM768::generateKeypair(pk, sk);
  unsigned long elapsed = micros() - start;
  if (ret != 0) {
    Serial.printf("ERROR: key generation failed: %s\n", errorName(ret));
    bootloader_random_disable();
    vTaskDelete(NULL);
    return;
  }
  Serial.printf("Key pair generated in %lu us\n", elapsed);
  printHex("Public key", pk, sizeof(pk));
  printMemInfo("After key generation");

  // --- 2. Encapsulation ---
  Serial.println("\n--- Encapsulation ---");
  start = micros();
  ret = MLKEM768::encapsulate(ct, senderSecret, pk, sizeof(pk));
  elapsed = micros() - start;

  // The last random numbers have been drawn.
  bootloader_random_disable();

  if (ret != 0) {
    Serial.printf("ERROR: encapsulation failed: %s\n", errorName(ret));
    MLKEM768::secureZero(sk, sizeof(sk));
    vTaskDelete(NULL);
    return;
  }
  Serial.printf("Encapsulated in %lu us\n", elapsed);
  printHex("Ciphertext", ct, sizeof(ct));
  printMemInfo("After encapsulation");

  // --- 3. Decapsulation ---
  Serial.println("\n--- Decapsulation ---");
  start = micros();
  ret = MLKEM768::decapsulate(receiverSecret, ct, sizeof(ct), sk, sizeof(sk));
  elapsed = micros() - start;
  bool same = memcmp(senderSecret, receiverSecret, sizeof(senderSecret)) == 0;
  Serial.printf("Decapsulated in %lu us: %s\n", elapsed,
                ret == 0 && same ? "both sides have the same shared secret"
                                 : "FAILED");
  printMemInfo("After decapsulation");

  // --- 4. A ciphertext that was altered ---
  Serial.println("\n--- Altered ciphertext ---");
  ct[0] ^= 0x01;  // Flip one bit
  ret = MLKEM768::decapsulate(receiverSecret, ct, sizeof(ct), sk, sizeof(sk));
  ct[0] ^= 0x01;
  same = memcmp(senderSecret, receiverSecret, sizeof(senderSecret)) == 0;
  Serial.printf("decapsulate() returns %s, and the shared secret %s\n",
                errorName(ret),
                same ? "is the sender's: WRONG!" : "is not the sender's");
  Serial.println("That is how ML-KEM rejects a ciphertext: the two sides end "
                 "up with different secrets,");
  Serial.println("and find out when the key they derive from them does not "
                 "work.");

  // --- 5. A public key that is not valid ---
  Serial.println("\n--- Invalid public key ---");
  static uint8_t badKey[MLKEM768::PUBLIC_KEY_SIZE];
  static uint8_t otherCt[MLKEM768::CIPHERTEXT_SIZE];
  uint8_t otherSecret[MLKEM768::SHARED_SECRET_SIZE];
  memcpy(badKey, pk, sizeof(pk));
  badKey[0] = 0xFF;  // The first number of the key is now 4095: too large
  badKey[1] |= 0x0F;
  ret = MLKEM768::checkPublicKey(badKey, sizeof(badKey));
  Serial.printf("checkPublicKey() returns %s\n", errorName(ret));
  memset(otherCt, 0xAA, sizeof(otherCt));
  memset(otherSecret, 0xAA, sizeof(otherSecret));
  ret = MLKEM768::encapsulate(otherCt, otherSecret, badKey, sizeof(badKey));
  Serial.printf("encapsulate() returns %s, and its outputs are %s\n",
                errorName(ret),
                allZero(otherCt, sizeof(otherCt)) &&
                        allZero(otherSecret, sizeof(otherSecret))
                    ? "zero"
                    : "NOT zero: WRONG!");

  // --- 6. A secret key that is damaged ---
  Serial.println("\n--- Damaged secret key ---");
  sk[sizeof(sk) - 100] ^= 0x01;  // One bit, as a flash error would do
  ret = MLKEM768::checkSecretKey(sk, sizeof(sk));
  Serial.printf("checkSecretKey() returns %s\n", errorName(ret));
  memset(otherSecret, 0xAA, sizeof(otherSecret));
  ret = MLKEM768::decapsulate(otherSecret, ct, sizeof(ct), sk, sizeof(sk));
  sk[sizeof(sk) - 100] ^= 0x01;
  Serial.printf("decapsulate() returns %s, and its output is %s\n",
                errorName(ret),
                allZero(otherSecret, sizeof(otherSecret)) ? "zero"
                                                          : "NOT zero: WRONG!");

  // --- 7. An input of the wrong length ---
  Serial.println("\n--- Wrong length ---");
  ret = MLKEM768::decapsulate(otherSecret, ct, sizeof(ct) - 1, sk, sizeof(sk));
  Serial.printf("decapsulate() with a ciphertext one byte short returns %s\n",
                errorName(ret));

  // Wipe what is secret
  MLKEM768::secureZero(sk, sizeof(sk));
  MLKEM768::secureZero(senderSecret, sizeof(senderSecret));
  MLKEM768::secureZero(receiverSecret, sizeof(receiverSecret));
  MLKEM768::secureZero(otherSecret, sizeof(otherSecret));

  Serial.println("\n========================================");
  printMemInfo("End");
  Serial.printf("Stack of the demo task: %u bytes, at least %u never used\n",
                (unsigned)TASK_STACK_BYTES,
                (unsigned)uxTaskGetStackHighWaterMark(NULL));
  Serial.println("Demo complete.");
  Serial.println("========================================");
  vTaskDelete(NULL);
}

void setup() {
  // Key generation and encapsulation draw random numbers. With Wi-Fi and
  // Bluetooth off, the hardware generator of the ESP32 needs this entropy
  // source to be on: see the mlkem_random_source example.
  bootloader_random_enable();

  Serial.begin(115200);
  delay(1000);
  // On the processor core this sketch runs on: a task on the other core of
  // a chip with two loses part of what it prints when Serial is the USB
  // port of the chip and the Arduino core is 2.0.x.
  if (xTaskCreatePinnedToCore(demoTask, "mlkem-demo", TASK_STACK_BYTES, NULL, 1,
                              NULL, xPortGetCoreID()) != pdPASS) {
    Serial.println("ERROR: could not create the demo task");
    bootloader_random_disable();
  }
}

void loop() {
  delay(1000);
}
