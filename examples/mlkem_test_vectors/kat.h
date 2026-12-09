/*
 * kat.h - mlkem-native's known-answer test (KAT), through the public API
 *
 * mlkem-native tests itself with the program test/src/gen_KAT.c: 100 times,
 * it generates a key pair, encapsulates and decapsulates, with randomness
 * derived from a fixed seed, and prints the public key, the secret key, the
 * ciphertext and the shared secret. The SHA-256 of everything it prints
 * must be the one mlkem-native publishes for the parameter set (kat-sha256
 * in its META.yml).
 *
 * run() follows the same procedure with the classes of this library and
 * produces the same text, byte for byte. It does not hash it: it hands the
 * text to an output function, a piece at a time, so that the whole text
 * (648,800 to 1,269,600 bytes) is never in memory. The sketch gives it a
 * function that feeds a SHA-256 and compares the result with sha256().
 *
 * While it runs, the library takes its randomness from a test source
 * (test_random.h). The default source is registered again before run()
 * returns, whatever the result.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef KAT_H
#define KAT_H

#include <stddef.h>
#include <stdint.h>

namespace kat {

/*
 * Receives the next piece of the text. Returns 0 to go on; any other value
 * stops the test.
 */
typedef int (*Output)(const uint8_t *text, size_t len, void *context);

enum Status {
  PASSED,
  UNKNOWN_PARAMETER_SET,
  KEYGEN_FAILED,
  ENCAPSULATE_FAILED,
  DECAPSULATE_FAILED,
  SECRETS_DIFFER, /* decapsulate() did not give the secret of encapsulate() */
  OUTPUT_STOPPED, /* the output function returned non-zero */
  WRONG_LENGTH    /* the text does not have the length it must have */
};

struct Result {
  Status status;
  unsigned iteration; /* the iteration it stopped in, from 0 */
  int code;           /* what the library or the output function returned */
  size_t bytes;       /* bytes of text handed to the output function */
};

/*
 * Run the test for parameterSet: 512, 768 or 1024.
 *
 * PASSED means that every operation succeeded and that the text has the
 * expected length. Whether it is the right text is for the caller to
 * decide, from its SHA-256.
 */
Result run(unsigned parameterSet, Output output, void *context);

/* Iterations of the test. */
unsigned iterations();

/* Length in bytes of the text for parameterSet; 0 if it is not one. */
size_t textBytes(unsigned parameterSet);

/* SHA-256 of the text for parameterSet as mlkem-native publishes it, 32
 * bytes; NULL if it is not one. */
const uint8_t *sha256(unsigned parameterSet);

const char *statusText(Status status);

} /* namespace kat */

#endif /* KAT_H */
