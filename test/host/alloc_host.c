/*
 * Test-only allocator for Linux builds of the library.
 *
 * Stands in for src/esp32/mlkem_esp32_alloc.c. It counts allocations and
 * can be told to fail one of them, to test the out-of-memory paths, and it
 * holds the core to what the ESP32 allocator relies on, as mlkem-native's
 * test/src/test_alloc.c does: every block is freed with the size it was
 * asked with, in the reverse order of allocation.
 *
 * Each block has exactly the size the core asked for, so that
 * AddressSanitizer sees an overrun of a single byte. The bytes counted are
 * the sizes rounded up to the core's alignment, which is what mlkem-native
 * counts.
 *
 * With MLKEM_ESP32_USE_STACK the core calls no allocator and the counters
 * stay at zero.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _POSIX_C_SOURCE 200112L

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#include "alloc_host.h"
#include "mlkem_esp32.h" /* declares the two functions, through the core's
                          * configuration */

/* Per thread: the core frees what it allocates within one call, so each
 * thread has its own blocks, in its own order, and a test with several
 * threads has no shared state here. */
static __thread int calls;   /* allocations requested since the last reset */
static __thread int fail_on; /* this allocation fails (1 = the next one);
                              * 0 = never */
static __thread int outstanding; /* blocks handed out and not yet freed */
static __thread size_t requested, requested_peak, largest_request;

void alloc_host_reset(int fail_on_call)
{
  calls = 0;
  fail_on = fail_on_call;
  requested_peak = requested;
  largest_request = 0;
}

int alloc_host_calls(void) { return calls; }
int alloc_host_outstanding(void) { return outstanding; }
size_t alloc_host_requested_peak(void) { return requested_peak; }
size_t alloc_host_largest_request(void) { return largest_request; }

#if !defined(MLKEM_ESP32_USE_STACK)

/* The blocks in use, in the order they were handed out. */
#define MAX_OUTSTANDING 64
static __thread struct
{
  void *ptr;
  size_t size;
} blocks[MAX_OUTSTANDING];

static void die(const char *what)
{
  fprintf(stderr, "alloc_host: %s\n", what);
  abort();
}

void *mlkem_esp32_alloc(size_t alignment, size_t size)
{
  void *ptr = NULL;

  calls++;
  if (fail_on != 0 && calls == fail_on)
  {
    return NULL;
  }
  if (alignment != MLK_DEFAULT_ALIGN)
  {
    die("the core asked for an alignment other than MLK_DEFAULT_ALIGN");
  }
  if (size == 0)
  {
    die("the core asked for an empty block");
  }
  if (outstanding == MAX_OUTSTANDING)
  {
    die("too many blocks in use");
  }
  if (posix_memalign(&ptr, alignment, size) != 0)
  {
    return NULL;
  }
  blocks[outstanding].ptr = ptr;
  blocks[outstanding].size = size;
  outstanding++;

  requested += MLK_ALIGN_UP(size);
  if (requested > requested_peak)
  {
    requested_peak = requested;
  }
  if (size > largest_request)
  {
    largest_request = size;
  }
  return ptr;
}

void mlkem_esp32_free(void *ptr, size_t size)
{
  if (ptr == NULL)
  {
    return;
  }
  if (outstanding == 0)
  {
    die("free of a block that is not in use");
  }
  if (blocks[outstanding - 1].ptr != ptr)
  {
    die("blocks are not freed in the reverse order of allocation");
  }
  if (blocks[outstanding - 1].size != size)
  {
    die("a block is freed with a size other than the one it was asked with");
  }
  outstanding--;
  requested -= MLK_ALIGN_UP(size);
  free(ptr);
}

#endif /* !MLKEM_ESP32_USE_STACK */
