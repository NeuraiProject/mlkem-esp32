/*
 * Two threads using the library at the same time, built with
 * ThreadSanitizer: any access to shared state that is not synchronized
 * stops the program.
 *
 * Each thread runs the three parameter sets, in a different order, so that
 * the code they share (Keccak, the arithmetic of the polynomials) runs in
 * both at once. In every round a thread:
 *
 *   - derives a key pair from a fixed seed and compares it with the one the
 *     main thread derived before the threads started;
 *   - makes a fresh key pair, encapsulates, decapsulates and compares the
 *     two secrets; checks both keys; extracts the public key;
 *   - decapsulates a damaged ciphertext and gets another secret.
 *
 * This is done twice:
 *
 *   default source     nothing registered: both threads draw from the
 *                      default source
 *   registered source  one source for both threads, with state of its own
 *                      (a counter and the bytes it hands out), guarded by a
 *                      mutex, as mlkem_esp32.h asks of a source that several
 *                      tasks use. It is registered before the threads start.
 *
 * What the library itself shares between threads is only the registration,
 * which is read and never written while they run. The test doubles of the
 * allocator and of the default source keep their counters per thread.
 *
 * The threads do not use the counters of port_api.h, which are not meant
 * for several threads: each one counts its own failures.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <cstdio>
#include <mutex>
#include <string>
#include <thread>

#include "alloc_host.h"
#include "port_api.h"

enum { THREADS = 2, ROUNDS = 20 };

/* The registered source: a keyed counter stream behind a mutex. The bytes
 * need not be good, only different every time. */
struct Shared {
  std::mutex mutex;
  uint64_t state;
  unsigned long calls;
  size_t bytes;
};

static int sharedSource(uint8_t *out, size_t outlen, void *context) {
  Shared *shared = static_cast<Shared *>(context);
  std::lock_guard<std::mutex> lock(shared->mutex);
  shared->calls++;
  shared->bytes += outlen;
  for (size_t i = 0; i < outlen; i++) {
    /* SplitMix64, one byte per step. */
    uint64_t z = (shared->state += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    out[i] = static_cast<uint8_t>((z ^ (z >> 31)) >> 56);
  }
  return 0;
}

/* What the main thread worked out before the threads start. */
struct Reference {
  Buf seed, pk, sk;
};

struct Worker {
  int id;
  const Reference *reference; /* one per parameter set */
  int failures;
  std::string firstFailure;
  unsigned long operations;
};

static void check(Worker *worker, bool ok, const Api &api, const char *what) {
  worker->operations++;
  if (!ok) {
    if (worker->failures == 0) {
      worker->firstFailure = std::string(api.name) + ": " + what;
    }
    worker->failures++;
  }
}

static void work(Worker *worker) {
  const Api *classes = allApis() + LEVELS;
  for (int round = 0; round < ROUNDS; round++) {
    for (int i = 0; i < LEVELS; i++) {
      /* Thread 0 goes 512, 768, 1024; thread 1 goes 1024, 512, 768; ... */
      const int level = (i + 2 * worker->id) % LEVELS;
      const Api &api = classes[level];
      const Reference &reference = worker->reference[level];

      Call derived = invoke(api, KEYPAIR_FROM_SEED, reference.seed);
      check(worker,
            derived.ret == 0 && derived.out1 == reference.pk &&
                derived.out2 == reference.sk,
            api, "the key pair of the seed");

      Call keys = invoke(api, KEYPAIR);
      check(worker, keys.ret == 0, api, "keypair");
      Call enc = invoke(api, ENCAPSULATE, keys.out1);
      check(worker, enc.ret == 0, api, "encapsulate");
      Call dec = invoke(api, DECAPSULATE, enc.out1, keys.out2);
      check(worker, dec.ret == 0 && dec.out1 == enc.out2, api,
            "decapsulate gives the sender's secret");
      check(worker, invoke(api, CHECK_PUBLIC_KEY, keys.out1).ret == 0, api,
            "check public key");
      check(worker, invoke(api, CHECK_SECRET_KEY, keys.out2).ret == 0, api,
            "check secret key");
      Call pub = invoke(api, PUBLIC_KEY_FROM_SECRET_KEY, keys.out2);
      check(worker, pub.ret == 0 && pub.out1 == keys.out1, api,
            "public key from secret key");

      Buf damaged = enc.out1;
      damaged[static_cast<size_t>(round) % damaged.size()] ^= 0x10;
      Call rejected = invoke(api, DECAPSULATE, damaged, keys.out2);
      check(worker, rejected.ret == 0 && rejected.out1 != enc.out2, api,
            "a damaged ciphertext gives another secret");
      check(worker, alloc_host_outstanding() == 0, api,
            "no working memory left allocated");
    }
  }
}

/* Run the threads with the source that is registered now. */
static void together(const char *name, const Reference *reference) {
  tally().current = name;
  Worker workers[THREADS];
  std::thread threads[THREADS];
  for (int i = 0; i < THREADS; i++) {
    workers[i].id = i;
    workers[i].reference = reference;
    workers[i].failures = 0;
    workers[i].operations = 0;
  }
  for (int i = 0; i < THREADS; i++) {
    threads[i] = std::thread(work, &workers[i]);
  }
  for (int i = 0; i < THREADS; i++) {
    threads[i].join();
  }
  unsigned long operations = 0;
  for (int i = 0; i < THREADS; i++) {
    expect(workers[i].failures == 0,
           "thread " + std::to_string(i) + ": " +
               std::to_string(workers[i].failures) + " failed, first: " +
               workers[i].firstFailure);
    operations += workers[i].operations;
  }
  std::printf("  %s: %d threads, %d rounds of the three parameter sets each, "
              "%lu checks inside the threads\n",
              name, static_cast<int>(THREADS), static_cast<int>(ROUNDS),
              operations);
}

int main() {
  const Api *classes = allApis() + LEVELS;
  Reference reference[LEVELS];
  tally().current = "reference";
  for (int level = 0; level < LEVELS; level++) {
    const Api &api = classes[level];
    reference[level].seed = Buf(api.seedBytes);
    for (size_t i = 0; i < api.seedBytes; i++) {
      reference[level].seed[i] = static_cast<uint8_t>(7 * i + level);
    }
    Call keys = invoke(api, KEYPAIR_FROM_SEED, reference[level].seed);
    expect(keys.ret == 0, "reference key pair");
    reference[level].pk = keys.out1;
    reference[level].sk = keys.out2;
  }

  mlkem::setRandomSource(nullptr);
  together("default source", reference);

  Shared shared;
  shared.state = 0x6D6C6B656D657370ull;
  shared.calls = 0;
  shared.bytes = 0;
  mlkem::setRandomSource(sharedSource, &shared);
  together("registered source behind a mutex", reference);
  mlkem::setRandomSource(nullptr);

  /* One request per key pair and one per encapsulation. */
  tally().current = "registered source";
  const unsigned long requests = 2ul * THREADS * ROUNDS * LEVELS;
  expect(shared.calls == requests,
         "the registered source got " + std::to_string(shared.calls) +
             " requests, expected " + std::to_string(requests));
  expect(shared.bytes == THREADS * ROUNDS * LEVELS * (64u + 32u),
         "the registered source was asked for " +
             std::to_string(shared.bytes) + " bytes");

  return verdict();
}
