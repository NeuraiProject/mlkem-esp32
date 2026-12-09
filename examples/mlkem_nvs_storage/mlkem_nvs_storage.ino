/*
 * An ML-KEM-768 key pair that survives reboots
 *
 * Keeps the key pair of the device in the ESP32's non-volatile storage
 * (NVS), so that the device has the same public key every time it starts.
 *
 * First boot:  generates a key pair and stores it.
 * Next boots:  loads the stored key pair.
 *
 * Then it encapsulates to the public key and decapsulates with the secret
 * key, to show that the key pair works. Reset the board and the public key
 * printed is the same.
 *
 * What is stored is the 64-byte seed of the key pair, in one NVS record
 * with a checksum; the key pair is computed from it again on every load. A
 * save that is interrupted leaves the previous key pair or the new one.
 *
 * NVS is not encrypted unless NVS encryption is enabled: without it, anyone
 * who can read the flash can read the key. And erasing a key does not
 * overwrite the flash that held it.
 *
 * MLKEM512_NVS and MLKEM1024_NVS work the same way.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <Arduino.h>
#include <bootloader_random.h>

#include <MLKEM768.h>
#include <MLKEM768_NVS.h>

/* One key pair per NVS namespace. */
static const char *NVS_NAMESPACE = "mlkem";

static uint8_t pk[MLKEM768::PUBLIC_KEY_SIZE];
static uint8_t sk[MLKEM768::SECRET_KEY_SIZE];
static uint8_t ct[MLKEM768::CIPHERTEXT_SIZE];

static void printHex(const char *label, const uint8_t *data, size_t len) {
  Serial.printf("%s (%u bytes): ", label, (unsigned)len);
  for (size_t i = 0; i < len && i < 16; i++) {
    Serial.printf("%02X", data[i]);
  }
  if (len > 16) {
    Serial.print("...");
  }
  Serial.println();
}

/* Load the key pair of the device, or make one the first time. */
static bool loadOrCreate() {
  mlkem::NvsError error;

  if (MLKEM768_NVS::hasKeypair(NVS_NAMESPACE)) {
    Serial.println("Found a key pair in NVS, loading...");
    unsigned long start = millis();
    if (!MLKEM768_NVS::loadKeypair(NVS_NAMESPACE, pk, sk, &error)) {
      Serial.printf("ERROR: could not load the key pair: %s\n",
                    mlkem::nvsErrorText(error));
      return false;
    }
    Serial.printf("Key pair loaded in %lu ms\n", millis() - start);
    return true;
  }

  Serial.println("No key pair in NVS. Generating one...");
  unsigned long start = millis();
  // If the key pair cannot be stored, it is not handed out either: pk and
  // sk are left at zero.
  if (!MLKEM768_NVS::generateAndSave(NVS_NAMESPACE, pk, sk, &error)) {
    Serial.printf("ERROR: could not generate and store a key pair: %s\n",
                  mlkem::nvsErrorText(error));
    return false;
  }
  Serial.printf("Key pair generated and stored in %lu ms\n", millis() - start);
  return true;
}

void setup() {
  // Key generation and encapsulation draw random numbers. With Wi-Fi and
  // Bluetooth off, the hardware generator of the ESP32 needs this entropy
  // source to be on: see the mlkem_random_source example.
  bootloader_random_enable();

  Serial.begin(115200);
  delay(1000);
  Serial.println();
  Serial.println("=== ML-KEM-768 key storage in NVS ===");

  if (!loadOrCreate()) {
    bootloader_random_disable();
    return;
  }
  printHex("Public key", pk, sizeof(pk));

  // Use the key pair: encapsulate to the public key, decapsulate with the
  // secret key.
  uint8_t senderSecret[MLKEM768::SHARED_SECRET_SIZE];
  uint8_t receiverSecret[MLKEM768::SHARED_SECRET_SIZE];
  int ret = MLKEM768::encapsulate(ct, senderSecret, pk, sizeof(pk));
  bootloader_random_disable();

  if (ret != 0) {
    Serial.println("ERROR: encapsulation failed");
  } else if (MLKEM768::decapsulate(receiverSecret, ct, sizeof(ct), sk,
                                   sizeof(sk)) != 0) {
    Serial.println("ERROR: decapsulation failed");
  } else if (memcmp(senderSecret, receiverSecret, sizeof(senderSecret)) == 0) {
    Serial.println("The stored key pair works: both shared secrets match.");
  } else {
    Serial.println("ERROR: the shared secrets differ");
  }

  /*
   * To erase the stored key pair, for example to replace it:
   *
   *   if (!MLKEM768_NVS::eraseKeypair(NVS_NAMESPACE)) { ... }
   */

  MLKEM768::secureZero(sk, sizeof(sk));
  MLKEM768::secureZero(senderSecret, sizeof(senderSecret));
  MLKEM768::secureZero(receiverSecret, sizeof(receiverSecret));
  Serial.println("=== Done. Reset the board: the public key will be the same. ===");
}

void loop() {
  delay(1000);
}
