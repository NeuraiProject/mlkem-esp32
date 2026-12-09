/*
 * test_random.h - a random source that returns the bytes a test dictates
 *
 * A test vector for an encapsulation gives the randomness the encapsulation
 * must use. encapsulate() takes its randomness from the random source of
 * the library, so the self-test registers this source while it runs and
 * tells it which bytes to return.
 *
 * A source that returns known bytes must not stay registered: every key and
 * every shared secret made after that would be predictable. So it is only
 * registered through a Session, which puts the default source back when it
 * goes out of scope, however the function that holds it ends.
 *
 * Not for several tasks at once: one task runs the self-test.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef TEST_RANDOM_H
#define TEST_RANDOM_H

#include <stddef.h>
#include <stdint.h>

namespace testrandom {

/* What the test source hands out at a time: the 32 bytes of randomness of
 * one encapsulation. */
enum : size_t { BYTES = 32 };

/*
 * While a Session exists, the library takes its randomness from the test
 * source. When the Session goes out of scope, the default source of the
 * library is registered again.
 *
 * It restores the default source, not one the program had registered
 * before: a program with a source of its own must register it again.
 */
class Session {
 public:
  Session();
  ~Session();

 private:
  Session(const Session &);
  Session &operator=(const Session &);
};

/*
 * The BYTES bytes that the next request will receive. They are handed out
 * once. A request with nothing to hand out, or for another number of bytes,
 * is refused, and the operation that made it fails with MLK_ERR_RNG_FAIL.
 *
 * bytes must stay valid until the operation that takes them returns.
 */
void provide(const uint8_t *bytes);

/* Requests the test source has received since the program started, refused
 * ones included. */
unsigned long requests();

/*
 * For the tests of these routines themselves, which run on a PC: refuse the
 * n-th request from now (1 is the next one), as if the source had failed.
 * 0 refuses none.
 */
void refuseRequest(unsigned long n);

} /* namespace testrandom */

#endif /* TEST_RANDOM_H */
