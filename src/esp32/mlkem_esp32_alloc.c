/*
 * mlkem_esp32_alloc.c - working memory from the ESP32 heap
 *
 * Used unless the library is built with MLKEM_ESP32_USE_STACK; see
 * mlkem_native_config.h. Blocks come from internal RAM: they hold secret
 * material, which should not sit in external PSRAM. The core wipes every
 * block before it calls mlkem_esp32_free().
 *
 * With MLKEM_ESP32_ALLOC_STATS two figures are tracked, for measurements;
 * mlkem_esp32.h describes them. A short critical section protects the
 * counters when several tasks use the library.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stddef.h>

#include "../mlkem_esp32.h" /* declares the two functions, through the
                             * core's configuration */

#if !defined(MLKEM_ESP32_USE_STACK)

#include <esp_heap_caps.h>

#define MLKEM_ESP32_HEAP_CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)

#if defined(MLKEM_ESP32_ALLOC_STATS)

#include <freertos/FreeRTOS.h>

static portMUX_TYPE stats_lock = portMUX_INITIALIZER_UNLOCKED;
static size_t requested, requested_peak, largest_request;
static size_t heap_free_at_reset, heap_peak;

/* What mlkem-native counts for a request in its MLK_TOTAL_ALLOC_*
 * constants: the size rounded up to its alignment, MLK_DEFAULT_ALIGN
 * (test/src/test_alloc.c in mlkem-native). The core always asks with that
 * alignment and frees with the size it asked for. */
#define REQUESTED_BYTES(size) MLK_ALIGN_UP(size)

void mlkem_esp32_alloc_stats_reset(void)
{
  size_t heap_free = heap_caps_get_free_size(MLKEM_ESP32_HEAP_CAPS);

  portENTER_CRITICAL(&stats_lock);
  requested_peak = requested;
  largest_request = 0;
  heap_peak = 0;
  heap_free_at_reset = heap_free;
  portEXIT_CRITICAL(&stats_lock);
}

static size_t read_counter(const size_t *counter)
{
  size_t value;
  portENTER_CRITICAL(&stats_lock);
  value = *counter;
  portEXIT_CRITICAL(&stats_lock);
  return value;
}

size_t mlkem_esp32_alloc_requested_peak(void)
{
  return read_counter(&requested_peak);
}

size_t mlkem_esp32_alloc_largest_request(void)
{
  return read_counter(&largest_request);
}

size_t mlkem_esp32_alloc_heap_peak(void) { return read_counter(&heap_peak); }

static void count_alloc(size_t size)
{
  size_t heap_free = heap_caps_get_free_size(MLKEM_ESP32_HEAP_CAPS);

  portENTER_CRITICAL(&stats_lock);
  requested += REQUESTED_BYTES(size);
  if (requested > requested_peak)
  {
    requested_peak = requested;
  }
  if (size > largest_request)
  {
    largest_request = size;
  }
  if (heap_free < heap_free_at_reset &&
      heap_free_at_reset - heap_free > heap_peak)
  {
    heap_peak = heap_free_at_reset - heap_free;
  }
  portEXIT_CRITICAL(&stats_lock);
}

#endif /* MLKEM_ESP32_ALLOC_STATS */

void *mlkem_esp32_alloc(size_t alignment, size_t size)
{
  void *ptr = heap_caps_aligned_alloc(alignment, size, MLKEM_ESP32_HEAP_CAPS);
#if defined(MLKEM_ESP32_ALLOC_STATS)
  if (ptr != NULL)
  {
    count_alloc(size);
  }
#endif
  return ptr;
}

void mlkem_esp32_free(void *ptr, size_t size)
{
#if defined(MLKEM_ESP32_ALLOC_STATS)
  if (ptr != NULL)
  {
    portENTER_CRITICAL(&stats_lock);
    requested -= REQUESTED_BYTES(size);
    portEXIT_CRITICAL(&stats_lock);
  }
#else
  (void)size;
#endif
  heap_caps_free(ptr);
}

#else /* !MLKEM_ESP32_USE_STACK */

/* The core keeps its working memory on the stack and calls neither. */
typedef int mlkem_esp32_alloc_unused;

#endif /* MLKEM_ESP32_USE_STACK */
