/*
 * Counters of the test-only default random source in rng_host.c.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef RNG_HOST_H
#define RNG_HOST_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Start counting again. */
void rng_host_reset(void);
/* Calls to the default source since the last reset. */
int rng_host_calls(void);
/* Bytes asked from the default source since the last reset. */
size_t rng_host_bytes(void);

#ifdef __cplusplus
}
#endif

#endif /* RNG_HOST_H */
