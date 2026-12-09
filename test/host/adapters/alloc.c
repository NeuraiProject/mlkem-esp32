/*
 * alloc.c - working memory of the core, for mlkem-native's tests
 *
 * The library's configuration takes the working memory of each operation
 * from mlkem_esp32_alloc(). On an ESP32 the port provides it. On the host it
 * is the C library's allocator.
 *
 * Each block has exactly the size the core asked for, as in upstream's
 * test/configs/custom_heap_alloc_config.h: rounding it up to the alignment
 * would hide small overruns from AddressSanitizer.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _POSIX_C_SOURCE 200112L

#include <stddef.h>
#include <stdlib.h>

#include "mlkem_native_config.h" /* declares the two functions */

#if !defined(MLKEM_ESP32_USE_STACK)

void *mlkem_esp32_alloc(size_t alignment, size_t size)
{
  void *ptr = NULL;
  if (posix_memalign(&ptr, alignment, size) != 0)
  {
    return NULL;
  }
  return ptr;
}

void mlkem_esp32_free(void *ptr, size_t size)
{
  (void)size;
  free(ptr);
}

#else /* !MLKEM_ESP32_USE_STACK */

/* The core keeps its working memory on the stack and calls neither. */
typedef int mlkem_host_alloc_unused;

#endif /* MLKEM_ESP32_USE_STACK */
