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
 * This sketch shows two things:
 *
 *   1. With the radio off, enabling the SAR ADC entropy source around the
 *      operations that draw random numbers.
 *   2. Registering a random source of your own. Here it is a guard in front
 *      of the hardware generator: it hands out random numbers only while
 *      the sketch has the entropy source on, and otherwise makes the
 *      operation fail. A key made from numbers that could be guessed is
 *      worse than no key, because afterwards nothing tells it apart from a
 *      good one.
 *
 * A program that has a generator of its own, such as a DRBG that it seeds
 * itself or a secure element, registers it in the same way.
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

#include <MLKEM768.h>

static uint8_t pk[MLKEM768::PUBLIC_KEY_SIZE];
static uint8_t sk[MLKEM768::SECRET_KEY_SIZE];
static uint8_t ct[MLKEM768::CIPHERTEXT_SIZE];

/* Whether the sketch has the entropy source on. The sketch keeps it up to
 * date: nothing in the ESP32 answers that question. */
static volatile bool entropySourceOn = false;

/*
 * A random source for the library. It fills `out` and returns 0, or returns
 * non-zero, and then the operation that asked fails with MLK_ERR_RNG_FAIL
 * and leaves its outputs at zero.
 *
 * `context` is the pointer given when the source was registered. The
 * library may call the source from several tasks at once, so a source that
 * keeps a state, as a DRBG does, must protect it with a lock. This one only
 * reads a flag.
 */
static int guardedSource(uint8_t *out, size_t outlen, void *context) {
  const volatile bool *sourceOn = (const volatile bool *)context;
  if (!*sourceOn) {
    return -1;
  }
  // The default source of the library: the hardware generator.
  return mlkem_esp32_default_rng(out, outlen, NULL);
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

/* What loop() repeats, for a serial monitor that is opened late. */
static const char *verdict = "Running...";

static bool allZero(const uint8_t *data, size_t size) {
  uint8_t any = 0;
  for (size_t i = 0; i < size; i++) {
    any |= data[i];
  }
  return any == 0;
}

void setup() {
  // --- 1. Hardware generator, with the entropy source enabled ---
  bootloader_random_enable();
  entropySourceOn = true;

  Serial.begin(115200);
  delay(1000);
  bool direct = roundTrip();
  Serial.printf("1. Key pair and shared secret with the SAR ADC entropy "
                "source on: %s\n",
                direct ? "OK" : "FAILED");

  // --- 2. A random source of your own ---
  // From here on, key generation and encapsulation draw from guardedSource,
  // for the three parameter sets. Register a source before other tasks
  // start using the library, and keep what its context points to alive:
  // entropySourceOn is static. mlkem::setRandomSource(nullptr) goes back to
  // the default source.
  mlkem::setRandomSource(guardedSource, (void *)&entropySourceOn);
  bool guarded = roundTrip();
  Serial.printf("2. The same through the registered source, entropy source "
                "on: %s\n",
                guarded ? "OK" : "FAILED");

  // The sketch is done with random numbers, or is about to start Wi-Fi or
  // to use the ADC: the flag first, then the entropy source.
  entropySourceOn = false;
  bootloader_random_disable();

  // --- 3. With the entropy source off, the registered source refuses ---
  memset(pk, 0xA5, sizeof(pk));
  memset(sk, 0xA5, sizeof(sk));
  int ret = MLKEM768::generateKeypair(pk, sk);
  bool refused = ret == MLK_ERR_RNG_FAIL && allZero(pk, sizeof(pk)) &&
                 allZero(sk, sizeof(sk));
  Serial.printf("3. Key generation with the entropy source off: %s\n",
                refused ? "refused with MLK_ERR_RNG_FAIL, and no key was "
                          "written"
                        : "NOT refused");
  MLKEM768::secureZero(sk, sizeof(sk));

  verdict = direct && guarded && refused
                ? "Done: the three steps behaved as described."
                : "FAILED: a step did not behave as described.";
  Serial.println(verdict);
}

void loop() {
  delay(5000);
  Serial.println(verdict);
}
