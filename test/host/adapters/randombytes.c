/*
 * randombytes.c - random source of the core, for mlkem-native's tests
 *
 * The library's configuration takes randomness from
 * mlkem_esp32_randombytes(). On an ESP32 the port provides it. For
 * upstream's tests on the host it is upstream's deterministic test generator
 * (test/notrandombytes), which those tests expect: it is not random.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stddef.h>
#include <stdint.h>

#include "mlkem_native_config.h" /* declares mlkem_esp32_randombytes() */
#include "notrandombytes.h"

int mlkem_esp32_randombytes(uint8_t *out, size_t outlen)
{
  return randombytes(out, outlen);
}
