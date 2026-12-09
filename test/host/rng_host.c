/*
 * Test-only default random source for Linux builds of the library.
 *
 * Stands in for src/esp32/mlkem_esp32_rng.c, which needs the ESP32 SDK: the
 * bytes come from the kernel. It counts its calls, so that a test can tell
 * whether an operation reached the default source, and one of them can be
 * made to fail. Never ship this file in firmware.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _DEFAULT_SOURCE

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/random.h>
#include <sys/types.h>

#include "mlkem_esp32.h"
#include "rng_host.h"

/* Per thread, so that a test with several threads has no shared state
 * here: the ESP32 source has none that this library can see. */
static __thread int calls;
static __thread size_t bytes;
static __thread int fail_on; /* this call fails (1 = the next one); 0 = never */
static __thread const void *last_context;

void rng_host_reset(void)
{
  calls = 0;
  bytes = 0;
  fail_on = 0;
  last_context = NULL;
}

int rng_host_calls(void) { return calls; }
size_t rng_host_bytes(void) { return bytes; }
const void *rng_host_last_context(void) { return last_context; }
void rng_host_fail_on(int call) { fail_on = call; }

int mlkem_esp32_default_rng(uint8_t *out, size_t outlen, void *context)
{
  last_context = context;
  calls++;
  bytes += outlen;
  if (fail_on != 0 && calls == fail_on)
  {
    /* A source that fails after writing: the library must not use it. */
    memset(out, 0x5A, outlen);
    return -1;
  }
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
