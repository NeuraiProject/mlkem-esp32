/*
 * Choosing the random source for ML-KEM
 *
 * A key pair is only as unpredictable as the random numbers it was
 * generated from, and so is every shared secret: encapsulation draws random
 * numbers too. By default this library takes them from the ESP32 hardware
 * generator, which produces true random numbers only while Wi-Fi or
 * Bluetooth is enabled, or while the SAR ADC entropy source is enabled.
 * Otherwise ESP-IDF documents its output as pseudo-random only. The library
 * enables none of them: that is for the sketch to do.
 *
 * This sketch shows two ways to work with the radio off:
 *
 *   1. Enable the SAR ADC entropy source around the operations that draw
 *      random numbers.
 *   2. Register a random source of your own. Here it is the CTR-DRBG of
 *      mbedTLS, seeded once while the entropy source is enabled, which then
 *      keeps working with the entropy source off.
 *
 * bootloader_random_enable() must not be used while Wi-Fi, Bluetooth, the
 * ADC or (on the ESP32) I2S are in use; disable it before starting them.
 *
 * https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/system/random.html
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <Arduino.h>
#include <bootloader_random.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>

#include <MLKEM768.h>

static uint8_t pk[MLKEM768::PUBLIC_KEY_SIZE];
static uint8_t sk[MLKEM768::SECRET_KEY_SIZE];
static uint8_t ct[MLKEM768::CIPHERTEXT_SIZE];

static mbedtls_entropy_context entropy;
static mbedtls_ctr_drbg_context drbg;
static SemaphoreHandle_t drbgLock;

/*
 * A random source for the library: fills out and returns 0, or returns
 * non-zero to make the operation fail.
 *
 * The library may call it from several tasks at once, and a DRBG has a
 * state that two tasks must not advance at the same time: hence the lock.
 */
static int drbgSource(uint8_t *out, size_t outlen, void *context) {
  mbedtls_ctr_drbg_context *generator = (mbedtls_ctr_drbg_context *)context;
  if (xSemaphoreTake(drbgLock, portMAX_DELAY) != pdTRUE) {
    return -1;
  }
  int ret = mbedtls_ctr_drbg_random(generator, out, outlen);
  xSemaphoreGive(drbgLock);
  return ret;
}

/* Generate a key pair, encapsulate to it and decapsulate. */
static bool roundTrip() {
  uint8_t senderSecret[MLKEM768::SHARED_SECRET_SIZE];
  uint8_t receiverSecret[MLKEM768::SHARED_SECRET_SIZE];
  bool ok = MLKEM768::generateKeypair(pk, sk) == 0 &&
            MLKEM768::encapsulate(ct, senderSecret, pk, sizeof(pk)) == 0 &&
            MLKEM768::decapsulate(receiverSecret, ct, sizeof(ct), sk,
                                  sizeof(sk)) == 0 &&
            memcmp(senderSecret, receiverSecret, sizeof(senderSecret)) == 0;
  MLKEM768::secureZero(sk, sizeof(sk));
  MLKEM768::secureZero(senderSecret, sizeof(senderSecret));
  MLKEM768::secureZero(receiverSecret, sizeof(receiverSecret));
  return ok;
}

void setup() {
  // --- 1. Hardware generator, with the entropy source enabled ---
  bootloader_random_enable();

  Serial.begin(115200);
  delay(1000);
  Serial.printf("1. Key pair and shared secret with the SAR ADC entropy "
                "source: %s\n",
                roundTrip() ? "OK" : "FAILED");

  // --- 2. A DRBG of your own as the random source ---
  // Seed it while the entropy source is still enabled.
  drbgLock = xSemaphoreCreateMutex();
  mbedtls_entropy_init(&entropy);
  mbedtls_ctr_drbg_init(&drbg);
  int ret = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy,
                                  (const unsigned char *)"mlkem-esp32", 11);
  bootloader_random_disable();

  if (drbgLock == NULL || ret != 0) {
    Serial.printf("2. Could not set up the DRBG (mbedTLS error %d)\n", ret);
  } else {
    // From here on, key generation and encapsulation draw from the DRBG,
    // for the three parameter sets. Register a source before other tasks
    // start using the library, and keep what it points to alive: drbg and
    // drbgLock are static.
    mlkem::setRandomSource(drbgSource, &drbg);
    Serial.printf("2. Key pair and shared secret with a registered CTR-DRBG, "
                  "entropy source off: %s\n",
                  roundTrip() ? "OK" : "FAILED");
  }

  Serial.println("Done.");
}

void loop() {
  delay(5000);
  Serial.println("Done.");
}
