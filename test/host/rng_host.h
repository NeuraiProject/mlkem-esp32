/*
 * Controls of the test-only default random source in rng_host.c.
 *
 * The counters are kept per thread: each thread sees the calls it made.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef RNG_HOST_H
#define RNG_HOST_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Start counting again, with no call set to fail. */
void rng_host_reset(void);
/* Calls to the default source since the last reset. */
int rng_host_calls(void);
/* Bytes asked from the default source since the last reset. */
size_t rng_host_bytes(void);
/* The context the default source was last called with. The library always
 * passes NULL. */
const void *rng_host_last_context(void);
/* Make the n-th call from the last reset fail (1 = the next one) after
 * filling the buffer with 0x5A; 0 lets all of them succeed. On an ESP32 the
 * default source cannot fail; this is here to test what the library does
 * with a source that does. */
void rng_host_fail_on(int call);

#ifdef __cplusplus
}
#endif

#endif /* RNG_HOST_H */
