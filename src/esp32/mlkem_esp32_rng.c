/*
 * mlkem_esp32_rng.c - the default random source: the ESP32 hardware RNG
 *
 * esp_fill_random() cannot report failure, and does not say whether an
 * entropy source is active. See mlkem_esp32.h for what the application has
 * to guarantee before it generates keys or encapsulates.
 *
 * Calls from several tasks. esp_fill_random() is a loop over esp_random(),
 * which reads the RNG register and keeps no lock and no buffer
 * (components/esp_hw_support/hw_random.c, read in ESP-IDF 5.5.4), so
 * concurrent calls cannot corrupt anything, and ESP-IDF's own components
 * call it from their tasks. The one thing its callers share is the time of
 * the last read, which esp_random() uses to wait between two reads of the
 * register so that entropy is not drawn faster than the hardware adds it.
 * That wait is not synchronized either: two cores reading at the same
 * moment can each see it as already served. ESP-IDF documents no
 * restriction on concurrent use, and nothing this library could do would
 * change it, since the rest of the firmware reads the same register.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <esp_random.h>

#include "../mlkem_esp32.h"

int mlkem_esp32_default_rng(uint8_t *out, size_t outlen, void *context)
{
  (void)context;
  esp_fill_random(out, outlen);
  return 0;
}
