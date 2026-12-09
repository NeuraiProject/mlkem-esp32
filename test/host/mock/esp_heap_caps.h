/*
 * Stand-in for esp_heap_caps.h of ESP-IDF, for the host tests of the NVS
 * classes: the two functions they use, over malloc().
 *
 * Each block has exactly the size asked for, so that AddressSanitizer sees
 * an overrun of a single byte. mockheap::state() counts the blocks, can make
 * one allocation fail, and notes two things the NVS classes promise: that
 * their blocks come from internal RAM, and that they are zero when they are
 * released.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef MOCK_ESP_HEAP_CAPS_H
#define MOCK_ESP_HEAP_CAPS_H

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <map>

/* The values of ESP-IDF. */
#define MALLOC_CAP_8BIT (1 << 2)
#define MALLOC_CAP_SPIRAM (1 << 10)
#define MALLOC_CAP_INTERNAL (1 << 11)

namespace mockheap {

struct State {
  std::map<void *, size_t> blocks; /* in use, with their sizes */
  int calls;         /* allocations asked for, a failed one included */
  int failOnCall;    /* this allocation fails (1 = the next); 0 = never */
  int otherCaps;     /* blocks asked with other capabilities than
                        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT */
  int dirtyFrees;    /* blocks released with a byte that was not zero */
  int unknownFrees;  /* pointers released that were not in use */
  size_t inUse, peak; /* bytes in use now, and the most at once */

  State() : otherCaps(0), dirtyFrees(0), unknownFrees(0), inUse(0) { reset(); }

  /* Start counting again, with no allocation set to fail. */
  void reset() {
    calls = 0;
    failOnCall = 0;
    peak = inUse;
  }
};

inline State &state() {
  static State s;
  return s;
}

} /* namespace mockheap */

inline void *heap_caps_malloc(size_t size, uint32_t caps) {
  mockheap::State &s = mockheap::state();
  s.calls++;
  if (caps != (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)) s.otherCaps++;
  if (s.failOnCall != 0 && s.calls == s.failOnCall) return NULL;
  void *ptr = malloc(size);
  if (ptr == NULL) return NULL;
  s.blocks[ptr] = size;
  s.inUse += size;
  if (s.inUse > s.peak) s.peak = s.inUse;
  return ptr;
}

inline void heap_caps_free(void *ptr) {
  mockheap::State &s = mockheap::state();
  if (ptr == NULL) return;
  std::map<void *, size_t>::iterator block = s.blocks.find(ptr);
  if (block == s.blocks.end()) {
    s.unknownFrees++;
    return;
  }
  const uint8_t *bytes = static_cast<const uint8_t *>(ptr);
  for (size_t i = 0; i < block->second; i++) {
    if (bytes[i] != 0) {
      s.dirtyFrees++;
      break;
    }
  }
  s.inUse -= block->second;
  s.blocks.erase(block);
  free(ptr);
}

#endif /* MOCK_ESP_HEAP_CAPS_H */
