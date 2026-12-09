/*
 * test_random.cpp - a random source that returns the bytes a test dictates
 *
 * See test_random.h.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "test_random.h"

#include <string.h>

#include <MLKEM.h>

namespace testrandom {
namespace {

/* The state of the source. It is static, and it is what the library gets as
 * the context of the source: a pointer that is valid for as long as the
 * program runs, whatever happens to the Session. */
struct State {
  const uint8_t *pending; /* bytes to hand out, or NULL */
  unsigned long requests;
  unsigned long refuseAt; /* request number to refuse, or 0 */
};

State state = {NULL, 0, 0};

int source(uint8_t *out, size_t outlen, void *context) {
  State *s = static_cast<State *>(context);
  s->requests++;
  if (s->refuseAt != 0 && s->requests == s->refuseAt) {
    s->refuseAt = 0;
    return -1;
  }
  if (s->pending == NULL || outlen != BYTES) {
    return -1;
  }
  memcpy(out, s->pending, BYTES);
  s->pending = NULL;
  return 0;
}

} /* namespace */

Session::Session() {
  state.pending = NULL;
  mlkem::setRandomSource(source, &state);
}

Session::~Session() {
  mlkem::setRandomSource(nullptr);
  state.pending = NULL;
  state.refuseAt = 0;
}

void provide(const uint8_t *bytes) { state.pending = bytes; }

unsigned long requests() { return state.requests; }

void refuseRequest(unsigned long n) {
  state.refuseAt = n == 0 ? 0 : state.requests + n;
}

} /* namespace testrandom */
