/*
 * Pre-check of a build of the host tests, in C: that a program compiled
 * with the options of that build links and runs, has pointers of the size
 * the build is meant to have, and that the sanitizers do stop a program.
 * Without this, a toolchain that cannot build for 32 bits, or a sanitizer
 * that is not there, would look like a failure of the tests, or worse, like
 * a pass.
 *
 *   sanitizer_check <bits>      0 if pointers and size_t have <bits> bits
 *   sanitizer_check overflow    writes one byte past a heap block:
 *                               AddressSanitizer must stop it
 *   sanitizer_check undefined   overflows a signed integer:
 *                               UndefinedBehaviorSanitizer must stop it
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
  /* volatile: the compiler must not see what is about to happen. */
  volatile size_t size = 16;
  volatile int large = INT_MAX;
  /* Through a volatile pointer, so that it is AddressSanitizer that sees
   * the write, at run time, and not the object size check of the other
   * sanitizer. */
  unsigned char *volatile block;
  unsigned bits;

  if (argc != 2)
  {
    return 2;
  }
  if (strcmp(argv[1], "overflow") == 0)
  {
    block = malloc(size);
    if (block == NULL)
    {
      return 2;
    }
    block[size] = 1;
    printf("the overflow was not detected (%u)\n", (unsigned)block[size]);
    free(block);
    return 0;
  }
  if (strcmp(argv[1], "undefined") == 0)
  {
    large = large + 1;
    printf("the undefined behaviour was not detected (%d)\n", (int)large);
    return 0;
  }
  bits = (unsigned)(CHAR_BIT * sizeof(void *));
  printf("C: pointers of %u bits, size_t of %u bits\n", bits,
         (unsigned)(CHAR_BIT * sizeof(size_t)));
  return (bits == (unsigned)atoi(argv[1]) && sizeof(size_t) == sizeof(void *))
             ? 0
             : 1;
}
