/*
 * Pre-check of a build of the host tests, in C++: the same as
 * sanitizer_check.c, for a program that uses the C++ standard library,
 * which a 32-bit build needs installed separately (g++-multilib).
 *
 *   sanitizer_check_cpp <bits>      0 if pointers and size_t have <bits> bits
 *   sanitizer_check_cpp overflow    writes past the end of a std::vector:
 *                                   AddressSanitizer must stop it
 *   sanitizer_check_cpp race        two threads write one variable with
 *                                   nothing between them: ThreadSanitizer
 *                                   must report it, in a build made with it
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <climits>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

static long shared;

static void bump() {
  for (int i = 0; i < 1000; i++) {
    shared = shared + 1;
  }
}

int main(int argc, char **argv) {
  if (argc != 2) {
    return 2;
  }
  const std::string what = argv[1];
  std::vector<unsigned char> block(16, 0);
  /* volatile: the compiler must not see what is about to happen. */
  volatile size_t size = block.size();
  if (what == "overflow") {
    unsigned char *volatile bytes = block.data();
    bytes[size] = 1;
    std::printf("the overflow was not detected (%u)\n",
                static_cast<unsigned>(bytes[size]));
    return 0;
  }
  if (what == "race") {
    std::thread first(bump), second(bump);
    first.join();
    second.join();
    std::printf("two threads counted to %ld\n", shared);
    return 0;
  }
  const unsigned bits = static_cast<unsigned>(CHAR_BIT * sizeof(void *));
  std::printf("C++: pointers of %u bits, size_t of %u bits\n", bits,
              static_cast<unsigned>(CHAR_BIT * sizeof(size_t)));
  return (std::to_string(bits) == what && sizeof(size_t) == sizeof(void *))
             ? 0
             : 1;
}
