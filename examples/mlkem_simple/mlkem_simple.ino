/*
 * ML-KEM-768 in its simplest form: two sides agree on a shared secret.
 *
 *   1. The receiver generates a key pair and gives out the public key.
 *   2. The sender encapsulates to that public key. It gets a shared secret,
 *      which it keeps, and a ciphertext, which it sends to the receiver.
 *   3. The receiver decapsulates the ciphertext with the secret key and
 *      gets the same shared secret.
 *
 * Here both sides are in one sketch. The shared secret is 32 bytes, ready
 * to derive an encryption key from: see the mlkem_encrypt_message example.
 *
 * It runs in setup(), on the default Arduino stack: the library takes its
 * working memory (up to 14.3 KB for ML-KEM-768) from the heap. The keys and
 * the ciphertext are static because together they take 4.7 KB.
 *
 * MLKEM512 and MLKEM1024 work the same way.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <Arduino.h>
#include <bootloader_random.h>

#include <MLKEM768.h>

static uint8_t pk[MLKEM768::PUBLIC_KEY_SIZE];
static uint8_t sk[MLKEM768::SECRET_KEY_SIZE];
static uint8_t ct[MLKEM768::CIPHERTEXT_SIZE];
static uint8_t senderSecret[MLKEM768::SHARED_SECRET_SIZE];
static uint8_t receiverSecret[MLKEM768::SHARED_SECRET_SIZE];

void setup() {
  // A key is only as unpredictable as the random numbers it is made from.
  // With Wi-Fi and Bluetooth off, the hardware generator of the ESP32 needs
  // this entropy source to be on: see the mlkem_random_source example.
  bootloader_random_enable();

  Serial.begin(115200);
  delay(1000);

  // 1. The receiver generates a key pair
  if (MLKEM768::generateKeypair(pk, sk) != 0) {
    Serial.println("Key generation failed!");
    bootloader_random_disable();
    return;
  }
  Serial.printf("Key pair generated (public key: %u bytes)\n",
                (unsigned)sizeof(pk));

  // 2. The sender encapsulates to the public key
  int ret = MLKEM768::encapsulate(ct, senderSecret, pk, sizeof(pk));

  // No more random numbers are needed from here on.
  bootloader_random_disable();

  if (ret != 0) {
    Serial.println("Encapsulation failed!");
    MLKEM768::secureZero(sk, sizeof(sk));
    return;
  }
  Serial.printf("Encapsulated (ciphertext: %u bytes)\n", (unsigned)sizeof(ct));

  // 3. The receiver decapsulates the ciphertext
  if (MLKEM768::decapsulate(receiverSecret, ct, sizeof(ct), sk, sizeof(sk)) != 0) {
    Serial.println("Decapsulation failed!");
  } else if (memcmp(senderSecret, receiverSecret, sizeof(senderSecret)) == 0) {
    Serial.println("Both sides have the same shared secret: OK!");
  } else {
    Serial.println("The shared secrets differ: FAILED!");
  }

  // Wipe what is secret
  MLKEM768::secureZero(sk, sizeof(sk));
  MLKEM768::secureZero(senderSecret, sizeof(senderSecret));
  MLKEM768::secureZero(receiverSecret, sizeof(receiverSecret));
}

void loop() {
  delay(1000);
}
