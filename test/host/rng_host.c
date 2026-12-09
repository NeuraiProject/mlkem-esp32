/*
 * Test-only default random source for Linux builds of the library.
 *
 * Stands in for src/esp32/mlkem_esp32_rng.c, which needs the ESP32 SDK: the
 * bytes come from the kernel. It counts its calls, so that a test can tell
 * whether an operation reached the default source. Never ship this file in
 * firmware.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _DEFAULT_SOURCE

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/random.h>
#include <sys/types.h>

#include "mlkem_esp32.h"
#include "rng_host.h"

static int calls;
static size_t bytes;

void rng_host_reset(void)
{
  calls = 0;
  bytes = 0;
}

int rng_host_calls(void) { return calls; }
size_t rng_host_bytes(void) { return bytes; }

int mlkem_esp32_default_rng(uint8_t *out, size_t outlen, void *context)
{
  (void)context;
  calls++;
  bytes += outlen;
  while (outlen > 0)
  {
    ssize_t got = getrandom(out, outlen, 0);
    if (got < 0)
    {
      if (errno == EINTR)
      {
        continue;
      }
      return -1;
    }
    if (got == 0)
    {
      return -1;
    }
    out += got;
    outlen -= (size_t)got;
  }
  return 0;
}
