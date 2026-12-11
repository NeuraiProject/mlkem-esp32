/*
 * Tests of the NVS key storage classes (MLKEM512_NVS, MLKEM768_NVS and
 * MLKEM1024_NVS), run against the stand-ins for ESP-IDF NVS and the
 * ESP32 heap in mock/.
 *
 * What the classes must guarantee:
 *
 *   1. What is loaded is a whole key pair, the one that was saved: the
 *      public key and every byte of the secret key. The last 32 bytes of a
 *      secret key (z) are covered by no cryptographic check, so the
 *      comparisons here are always byte by byte, never "the key works".
 *   2. A save or an erase that is cut off, or that fails, leaves the
 *      previous key pair or the new one. Every storage operation is cut
 *      off in turn; and after a save that reported success, what loads is
 *      exactly the new one.
 *   3. A record that is not exactly what was written never loads: flipped
 *      bits, truncations, mixes of two records, and records with a good
 *      CRC and a wrong field.
 *   4. Lengths are checked before anything else, failures are reported
 *      with their reason, and every output is zero after a failure.
 *   5. The memory the classes take is internal RAM, and it is zero when it
 *      is released.
 *
 * The two key pairs of every test come from two fixed seeds, so that a run
 * can be repeated.
 *
 * What this cannot show is how a real ESP32 behaves when it is reset in
 * the middle of a write: here a write to NVS either happens or does not.
 * That is tested on the board.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "MLKEM1024_NVS.h"
#include "MLKEM512_NVS.h"
#include "MLKEM768_NVS.h"
#include "alloc_host.h"
#include "port_api.h"
#include "rng_host.h"

using mlkem::NvsError;

static const char *const NS = "id";
static const char *const RECORD_KEY = "mlkem_key";
enum { HEADER = 10, CRC = 4, SEED_RECORD = 78 };

static mocknvs::State &nvs() { return mocknvs::state(); }
static mockheap::State &heap() { return mockheap::state(); }

/****************************** The storage ********************************/

static bool stored(const char *ns = NS) {
  std::map<std::string, mocknvs::Namespace>::iterator it = nvs().data.find(ns);
  return it != nvs().data.end() && it->second.count(RECORD_KEY) == 1;
}

/* Entries of any name in the namespace. */
static size_t entries(const char *ns = NS) {
  std::map<std::string, mocknvs::Namespace>::iterator it = nvs().data.find(ns);
  return it == nvs().data.end() ? 0 : it->second.size();
}

/* The record as stored. Creates an empty one if there is none. */
static mocknvs::Blob &record(const char *ns = NS) {
  return nvs().data[ns][RECORD_KEY];
}

/* Leave exactly target free entries in the partition. */
static void setFree(size_t target) {
  nvs().otherEntries = 0;
  nvs().otherEntries = nvs().totalEntries - nvs().usedEntries() - target;
}

/* CRC-32 with a table: not the code under test, which works bit by bit. */
static uint32_t referenceCrc(const uint8_t *data, size_t len) {
  static uint32_t table[256];
  static bool made = false;
  if (!made) {
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t c = i;
      for (int k = 0; k < 8; k++) {
        c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      }
      table[i] = c;
    }
    made = true;
  }
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < len; i++) {
    crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
  }
  return crc ^ 0xFFFFFFFFu;
}

static uint32_t le32(const uint8_t *p) {
  return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 |
         static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
}

/* Give a record the CRC of its content, so that what is tested is the
 * check behind the CRC. */
static mocknvs::Blob sealed(mocknvs::Blob r) {
  if (r.size() < CRC) {
    return r;
  }
  size_t n = r.size() - CRC;
  uint32_t crc = referenceCrc(r.data(), n);
  for (int i = 0; i < CRC; i++) {
    r[n + i] = static_cast<uint8_t>(crc >> (8 * i));
  }
  return r;
}

static mocknvs::Blob withByte(mocknvs::Blob r, size_t at, uint8_t value) {
  if (at < r.size()) {
    r[at] = value;
  }
  return sealed(r);
}

static mocknvs::Blob withParameterSet(mocknvs::Blob r, unsigned value) {
  r = withByte(r, 6, static_cast<uint8_t>(value & 0xFF));
  return withByte(r, 7, static_cast<uint8_t>(value >> 8));
}

/* A record with its payload made n bytes long, the length field and the
 * CRC agreeing with it. */
static mocknvs::Blob withPayloadLength(const mocknvs::Blob &r, size_t n) {
  if (r.size() < HEADER + CRC) {
    return r;
  }
  mocknvs::Blob out(r.begin(), r.begin() + HEADER);
  for (size_t i = 0; i < n; i++) {
    out.push_back(HEADER + i < r.size() - CRC ? r[HEADER + i] : 0x77);
  }
  out[8] = static_cast<uint8_t>(n & 0xFF);
  out[9] = static_cast<uint8_t>(n >> 8);
  out.resize(out.size() + CRC);
  return sealed(out);
}

static Buf flipped(const Buf &in, size_t at) {
  Buf out = in;
  out[at] ^= 0x01;
  return out;
}

/**************************** The key pairs ********************************/

/* One of the two key pairs of the tests, from its fixed seed. */
template <typename K>
struct Identity {
  Buf seed, pk, sk;
  explicit Identity(int which)
      : seed(K::SEED_SIZE), pk(K::PUBLIC_KEY_SIZE), sk(K::SECRET_KEY_SIZE) {
    for (size_t i = 0; i < seed.size(); i++) {
      seed[i] = static_cast<uint8_t>(which == 0 ? i : 255 - i);
    }
    expect(K::generateKeypairFromSeed(pk.data(), sk.data(), seed.data(),
                                      seed.size()) == 0,
           "a key pair from a fixed seed");
  }
};

/* What loadKeypair() gives. The outputs start filled with 0xA5 and the
 * reason with a value loadKeypair() never reports. */
template <typename Store>
struct Loaded {
  typedef typename Store::Key K;
  bool ok;
  NvsError error;
  Buf pk, sk;
  explicit Loaded(const char *ns = NS)
      : ok(false),
        error(NvsError::WRITE_FAILED),
        pk(K::PUBLIC_KEY_SIZE, 0xA5),
        sk(K::SECRET_KEY_SIZE, 0xA5) {
    ok = Store::loadKeypair(ns, pk.data(), sk.data(), &error);
  }
  /* The public key and the whole secret key, byte by byte. */
  bool is(const Identity<K> &id) const {
    return ok && error == NvsError::OK && pk == id.pk && sk == id.sk;
  }
  bool failed(NvsError why) const {
    return !ok && error == why && pk.allZero() && sk.allZero();
  }
};

enum Format { SEED, SECRET_KEY, FORMATS };
static const char *const formatNames[FORMATS] = {"seed record",
                                                 "secret-key record"};

template <typename Store>
static bool save(Format format, const Identity<typename Store::Key> &id,
                 NvsError *error = nullptr, const char *ns = NS) {
  return format == SEED
             ? Store::saveSeed(ns, id.seed.data(), id.seed.size(), error)
             : Store::saveKeypair(ns, id.pk.data(), id.pk.size(),
                                  id.sk.data(), id.sk.size(), error);
}

/* A random source that hands out the bytes it was given, to one request of
 * exactly that size. */
struct Fixed {
  const uint8_t *bytes;
  size_t size;
  int calls;
  bool wrong;
};

static int fixedSource(uint8_t *out, size_t outlen, void *context) {
  Fixed *f = static_cast<Fixed *>(context);
  f->calls++;
  if (outlen != f->size || f->calls != 1) {
    f->wrong = true;
    return -1;
  }
  std::memcpy(out, f->bytes, outlen);
  return 0;
}

static int failingSource(uint8_t *out, size_t outlen, void *) {
  std::memset(out, 0x5A, outlen);
  return 1;
}

/* What generateAndSave() gives when the random source hands out the seed
 * of id. */
template <typename Store>
struct Generated {
  typedef typename Store::Key K;
  bool ok;
  NvsError error;
  Buf pk, sk;
  int calls;
  bool wrong;
  explicit Generated(const Identity<K> &id)
      : ok(false),
        error(NvsError::NOT_FOUND),
        pk(K::PUBLIC_KEY_SIZE, 0xA5),
        sk(K::SECRET_KEY_SIZE, 0xA5) {
    Fixed f = {id.seed.data(), id.seed.size(), 0, false};
    mlkem::setRandomSource(fixedSource, &f);
    ok = Store::generateAndSave(NS, pk.data(), sk.data(), &error);
    mlkem::setRandomSource(nullptr);
    calls = f.calls;
    wrong = f.wrong;
  }
  bool is(const Identity<K> &id) const {
    return ok && error == NvsError::OK && pk == id.pk && sk == id.sk;
  }
  bool failed(NvsError why) const {
    return !ok && error == why && pk.allZero() && sk.allZero();
  }
};

/******************************* The format ********************************/

/* The record on flash is a format other versions must read: it is written
 * out here, with the CRC of the seed record computed with Python's zlib. */
template <typename Store>
static void format(unsigned parameterSet, const uint8_t *seedRecordCrc) {
  typedef typename Store::Key K;
  const Identity<K> a(0);
  NvsError error = NvsError::WRITE_FAILED;
  nvs().reset();

  expect(Store::saveSeed(NS, a.seed.data(), a.seed.size(), &error) &&
             error == NvsError::OK,
         "saveSeed succeeds");
  const uint8_t seedHeader[HEADER] = {'M',
                                      'L',
                                      'K',
                                      'K',
                                      1,
                                      1,
                                      static_cast<uint8_t>(parameterSet & 0xFF),
                                      static_cast<uint8_t>(parameterSet >> 8),
                                      64,
                                      0};
  mocknvs::Blob expected(seedHeader, seedHeader + HEADER);
  expected.insert(expected.end(), a.seed.data(), a.seed.data() + a.seed.size());
  expected.insert(expected.end(), seedRecordCrc, seedRecordCrc + CRC);
  expect(entries() == 1 && stored() && record() == expected &&
             expected.size() == SEED_RECORD,
         "the seed record is the 78 bytes of the format, in one entry");

  error = NvsError::WRITE_FAILED;
  expect(save<Store>(SECRET_KEY, a, &error) && error == NvsError::OK,
         "saveKeypair succeeds");
  const size_t n = K::SECRET_KEY_SIZE;
  const uint8_t keyHeader[HEADER] = {'M',
                                     'L',
                                     'K',
                                     'K',
                                     1,
                                     2,
                                     static_cast<uint8_t>(parameterSet & 0xFF),
                                     static_cast<uint8_t>(parameterSet >> 8),
                                     static_cast<uint8_t>(n & 0xFF),
                                     static_cast<uint8_t>(n >> 8)};
  const mocknvs::Blob r = record();
  expect(entries() == 1 && r.size() == HEADER + n + CRC &&
             std::memcmp(r.data(), keyHeader, HEADER) == 0 &&
             std::memcmp(r.data() + HEADER, a.sk.data(), n) == 0 &&
             le32(r.data() + HEADER + n) == referenceCrc(r.data(), HEADER + n),
         "the secret-key record is the header, the secret key and the CRC, "
         "in one entry");
}

/******************************** Basics ***********************************/

template <typename Store>
static void basics() {
  typedef typename Store::Key K;
  const Identity<K> a(0), b(1);
  NvsError error = NvsError::WRITE_FAILED;
  Buf pk(K::PUBLIC_KEY_SIZE, 0xA5);
  nvs().reset();

  expect(a.pk != b.pk && a.sk != b.sk, "the two key pairs differ");
  expect(!Store::hasKeypair(NS), "a namespace that does not exist has no key");
  expect(Loaded<Store>().failed(NvsError::NOT_FOUND),
         "loading where there is nothing: NOT_FOUND, outputs zero");
  expect(!Store::loadPublicKey(NS, pk.data(), &error) &&
             error == NvsError::NOT_FOUND && pk.allZero(),
         "loadPublicKey where there is nothing: NOT_FOUND, output zero");
  error = NvsError::WRITE_FAILED;
  expect(Store::eraseKeypair(NS, &error) && error == NvsError::OK,
         "erasing where there is nothing succeeds");
  expect(nvs().data.empty(), "erasing a missing key creates no namespace");
  nvs().data.emplace(NS, mocknvs::Namespace());
  expect(!Store::hasKeypair(NS) && Loaded<Store>().failed(NvsError::NOT_FOUND),
         "a namespace that exists and is empty has no key");

  for (int f = 0; f < FORMATS; f++) {
    const Format format = static_cast<Format>(f);
    const std::string what = formatNames[f];

    error = NvsError::WRITE_FAILED;
    expect(save<Store>(format, a, &error) && error == NvsError::OK,
           what + ": saving succeeds");
    expect(Store::hasKeypair(NS) && entries() == 1,
           what + ": the namespace holds a key, in one entry");
    const Loaded<Store> first;
    expect(first.is(a), what + ": loading gives the public key and the whole "
                               "secret key that were saved");
    pk = Buf(K::PUBLIC_KEY_SIZE, 0xA5);
    error = NvsError::WRITE_FAILED;
    expect(Store::loadPublicKey(NS, pk.data(), &error) &&
               error == NvsError::OK && pk == a.pk,
           what + ": loadPublicKey gives the public key");

    Buf ct(K::CIPHERTEXT_SIZE), sent(K::SHARED_SECRET_SIZE),
        received(K::SHARED_SECRET_SIZE, 0xA5);
    expect(K::encapsulate(ct.data(), sent.data(), first.pk.data(),
                          first.pk.size()) == 0 &&
               K::decapsulate(received.data(), ct.data(), ct.size(),
                              first.sk.data(), first.sk.size()) == 0 &&
               sent == received,
           what + ": the loaded pair encapsulates and decapsulates");

    error = NvsError::WRITE_FAILED;
    expect(save<Store>(format, b, &error) && error == NvsError::OK &&
               Loaded<Store>().is(b) && entries() == 1,
           what + ": saving again replaces the key pair");
    error = NvsError::WRITE_FAILED;
    expect(Store::eraseKeypair(NS, &error) && error == NvsError::OK &&
               !stored() && !Store::hasKeypair(NS) &&
               Loaded<Store>().failed(NvsError::NOT_FOUND),
           what + ": eraseKeypair removes it");
  }

  /* generateAndSave(), with the default source and with a known seed. */
  rng_host_reset();
  Buf gpk(K::PUBLIC_KEY_SIZE, 0xA5), gsk(K::SECRET_KEY_SIZE, 0xA5);
  error = NvsError::WRITE_FAILED;
  expect(Store::generateAndSave(NS, gpk.data(), gsk.data(), &error) &&
             error == NvsError::OK,
         "generateAndSave succeeds");
  expect(rng_host_calls() == 1 && rng_host_bytes() == K::SEED_SIZE,
         "generateAndSave asks the random source for 64 bytes, once");
  expect(stored() && record().size() == SEED_RECORD && record()[5] == 1 &&
             entries() == 1,
         "generateAndSave stores a seed record");
  const Loaded<Store> generated;
  expect(generated.ok && generated.pk == gpk && generated.sk == gsk &&
             !gpk.allZero() && !gsk.allZero(),
         "loading gives the key pair generateAndSave returned");
  const Generated<Store> known(b);
  expect(known.is(b) && known.calls == 1 && !known.wrong &&
             Loaded<Store>().is(b),
         "generateAndSave uses the 64 random bytes as the seed, as "
         "generateKeypair does");

  /* Which operations ask for randomness. */
  rng_host_reset();
  expect(save<Store>(SEED, a) && Loaded<Store>().is(a) &&
             Store::loadPublicKey(NS, pk.data()) && Store::hasKeypair(NS) &&
             Store::eraseKeypair(NS) && rng_host_calls() == 0,
         "saveSeed, loading and erasing ask for no randomness");
  expect(save<Store>(SECRET_KEY, a) && rng_host_calls() == 1 &&
             rng_host_bytes() == K::SHARED_SECRET_SIZE,
         "saveKeypair asks the random source for 32 bytes, once, for its "
         "check");
  expect(Loaded<Store>().is(a) && Store::loadPublicKey(NS, pk.data()) &&
             rng_host_calls() == 1,
         "loading a secret-key record asks for no randomness");
}

/******************************** Lengths **********************************/

template <typename Store>
static void lengths() {
  typedef typename Store::Key K;
  const Identity<K> a(0), b(1);
  const size_t pk = K::PUBLIC_KEY_SIZE, sk = K::SECRET_KEY_SIZE;
  nvs().reset();
  expect(save<Store>(SEED, a), "setup");
  nvs().clearFaults();
  heap().reset();
  rng_host_reset();
  alloc_host_reset(0);

  int tried = 0, refused = 0;
  const size_t seeds[] = {0, 1, 32, 63, 65, 128};
  for (size_t i = 0; i < sizeof(seeds) / sizeof(seeds[0]); i++) {
    /* A block of exactly the length given: reading past it is caught. */
    const Buf seed = b.seed.resized(seeds[i]);
    NvsError error = NvsError::OK;
    tried++;
    if (!Store::saveSeed(NS, seed.data(), seed.size(), &error) &&
        error == NvsError::INVALID_LENGTH) {
      refused++;
    }
  }
  const size_t pairs[][2] = {{pk - 1, sk}, {pk + 1, sk}, {0, sk},
                             {pk, sk - 1}, {pk, sk + 1}, {pk, 0},
                             {sk, pk},     {pk, pk},     {sk, sk}};
  for (size_t i = 0; i < sizeof(pairs) / sizeof(pairs[0]); i++) {
    const Buf p = b.pk.resized(pairs[i][0]), s = b.sk.resized(pairs[i][1]);
    NvsError error = NvsError::OK;
    tried++;
    if (!Store::saveKeypair(NS, p.data(), p.size(), s.data(), s.size(),
                            &error) &&
        error == NvsError::INVALID_LENGTH) {
      refused++;
    }
  }
  expect(refused == tried,
         describe("a seed or a key of the wrong length is refused with "
                  "INVALID_LENGTH",
                  "lengths tried", tried));
  expect(nvs().putCalls == 0 && heap().calls == 0 && rng_host_calls() == 0 &&
             alloc_host_calls() == 0,
         "a wrong length is refused before memory, randomness or storage "
         "is touched");
  expect(Loaded<Store>().is(a),
         "after the refusals the stored key pair is the one that was there");
}

/************************** Pairs that are refused *************************/

template <typename Store>
static void refusals() {
  typedef typename Store::Key K;
  const Identity<K> a(0), b(1);
  /* A secret key is the secret part, the public key, its hash and z. */
  const size_t pkAt = K::SECRET_KEY_SIZE - K::PUBLIC_KEY_SIZE - 64;
  const size_t hashAt = K::SECRET_KEY_SIZE - 64;
  const size_t zAt = K::SECRET_KEY_SIZE - 32;

  nvs().reset();
  expect(save<Store>(SEED, a), "setup");

  struct Case {
    const char *what;
    Buf pk, sk;
    bool pairwise; /* only the pairwise check can refuse it */
  };
  const Case cases[] = {
      {"the public key of another secret key", a.pk, b.sk, false},
      {"a public key with a flipped bit", flipped(b.pk, 5), b.sk, false},
      {"a secret key whose public part has a flipped bit", b.pk,
       flipped(b.sk, pkAt + 7), false},
      {"a secret key whose hash has a flipped bit", b.pk,
       flipped(b.sk, hashAt), false},
      {"a secret key whose secret part has a flipped bit at its start", b.pk,
       flipped(b.sk, 0), true},
      {"a secret key whose secret part has a flipped bit at its end", b.pk,
       flipped(b.sk, pkAt - 1), true}};
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
    const Case &c = cases[i];
    NvsError error = NvsError::OK;
    nvs().clearFaults();
    rng_host_reset();
    const bool ok = Store::saveKeypair(NS, c.pk.data(), c.pk.size(),
                                       c.sk.data(), c.sk.size(), &error);
    expect(!ok && error == NvsError::INVALID_KEY && nvs().putCalls == 0,
           std::string("saveKeypair refuses ") + c.what);
    /* The hash check lets the last two through: what refuses them is that
     * the pair does not decapsulate what it encapsulates. */
    expect(rng_host_calls() == (c.pairwise ? 1 : 0),
           std::string(c.what) +
               (c.pairwise ? ": refused by the pairwise check"
                           : ": refused before the pairwise check"));
  }
  expect(Loaded<Store>().is(a),
         "after the refusals the stored key pair is the one that was there");
  expect(save<Store>(SECRET_KEY, b) && Loaded<Store>().is(b),
         "control: the same pair, untouched, is accepted");

  /* z cannot be validated by anyone: any 32 bytes are a valid z. It is
   * stored as given, and loaded as stored. */
  const Buf other = flipped(a.sk, zAt + 3);
  expect(Store::saveKeypair(NS, a.pk.data(), a.pk.size(), other.data(),
                            other.size()),
         "a secret key with another z is a valid secret key");
  const Loaded<Store> loaded;
  expect(loaded.ok && loaded.pk == a.pk && loaded.sk == other &&
             loaded.sk != a.sk,
         "z is stored and loaded as given, byte by byte");
}

/**************************** Damaged records ******************************/

template <typename Store>
static int damaged(unsigned parameterSet) {
  typedef typename Store::Key K;
  const Identity<K> a(0);
  const size_t pkAt = K::SECRET_KEY_SIZE - K::PUBLIC_KEY_SIZE - 64;
  int records = 0;

  for (int f = 0; f < FORMATS; f++) {
    const Format format = static_cast<Format>(f);
    const std::string what = formatNames[f];
    nvs().reset();
    const size_t size =
        HEADER + (format == SEED ? K::SEED_SIZE : K::SECRET_KEY_SIZE) + CRC;
    if (!expect(save<Store>(format, a) && stored() && record().size() == size,
                what + ": setup")) {
      continue;
    }
    const mocknvs::Blob good = record();

    /* Flipped bits: all of them in a seed record, one in every byte of a
     * secret-key record. */
    int tried = 0, caught = 0;
    for (size_t at = 0; at < good.size(); at++) {
      for (unsigned bit = 0; bit < 8; bit++) {
        if (format == SECRET_KEY && bit != at % 8) {
          continue;
        }
        record() = good;
        record()[at] ^= static_cast<uint8_t>(1u << bit);
        tried++;
        if (Loaded<Store>().failed(NvsError::INVALID_RECORD)) {
          caught++;
        }
      }
    }
    expect(caught == tried,
           describe(what + ": a flipped bit, wherever it is, is rejected as "
                           "INVALID_RECORD with the outputs zero",
                    "records tried", tried));
    records += tried;

    /* Every shorter length, and some longer ones. */
    tried = caught = 0;
    for (size_t n = 0; n < good.size(); n++) {
      record().assign(good.begin(), good.begin() + n);
      tried++;
      if (Loaded<Store>().failed(NvsError::INVALID_RECORD)) {
        caught++;
      }
    }
    const size_t longer[] = {good.size() + 1, good.size() + 32, 3183, 5000,
                             70000};
    for (size_t i = 0; i < sizeof(longer) / sizeof(longer[0]); i++) {
      mocknvs::Blob r = good;
      r.resize(longer[i], 0);
      record() = r;
      tried++;
      if (Loaded<Store>().failed(NvsError::INVALID_RECORD)) {
        caught++;
      }
    }
    expect(caught == tried,
           describe(what + ": a record of any other length is rejected",
                    "records tried", tried));
    records += tried;
    expect(Store::hasKeypair(NS),
           what + ": hasKeypair does not validate what is stored");

    /* A good CRC and a wrong field. First, that the CRC made here is the
     * one the classes make. */
    expect(sealed(good) == good, what + ": control of the test's own CRC");
    struct Case {
      const char *what;
      mocknvs::Blob r;
      NvsError expected;
    };
    const unsigned other = parameterSet == 512 ? 768 : 512;
    const size_t payload = good.size() - HEADER - CRC;
    const Case cases[] = {
        {"another magic", withByte(good, 0, 'X'), NvsError::INVALID_RECORD},
        {"format version 0", withByte(good, 4, 0), NvsError::INVALID_RECORD},
        {"format version 2", withByte(good, 4, 2), NvsError::INVALID_RECORD},
        {"content type 0", withByte(good, 5, 0), NvsError::INVALID_RECORD},
        {"content type 3", withByte(good, 5, 3), NvsError::INVALID_RECORD},
        {"the other content type",
         withByte(good, 5, static_cast<uint8_t>(format == SEED ? 2 : 1)),
         NvsError::INVALID_RECORD},
        {"parameter set 0", withParameterSet(good, 0),
         NvsError::INVALID_RECORD},
        {"parameter set 256", withParameterSet(good, 256),
         NvsError::INVALID_RECORD},
        {"parameter set 999", withParameterSet(good, 999),
         NvsError::INVALID_RECORD},
        {"parameter set 2048", withParameterSet(good, 2048),
         NvsError::INVALID_RECORD},
        /* A seed has the size of a seed of any parameter set; a secret key
         * has the size of its own only. */
        {"the number of another parameter set", withParameterSet(good, other),
         format == SEED ? NvsError::WRONG_PARAMETER_SET
                        : NvsError::INVALID_RECORD},
        {"a length field that is one more",
         withByte(good, 8, static_cast<uint8_t>(good[8] + 1)),
         NvsError::INVALID_RECORD},
        {"a payload one byte shorter", withPayloadLength(good, payload - 1),
         NvsError::INVALID_RECORD},
        {"a payload one byte longer", withPayloadLength(good, payload + 1),
         NvsError::INVALID_RECORD},
        {"no payload", withPayloadLength(good, 0), NvsError::INVALID_RECORD}};
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
      record() = cases[i].r;
      expect(Loaded<Store>().failed(cases[i].expected),
             what + ", with a good CRC and " + cases[i].what +
                 ": rejected, outputs zero");
      records++;
    }
    if (format == SECRET_KEY) {
      record() = withByte(good, HEADER + pkAt + 9,
                          static_cast<uint8_t>(good[HEADER + pkAt + 9] ^ 0x20));
      expect(Loaded<Store>().failed(NvsError::INVALID_KEY),
             what + ", with a good CRC and a secret key that fails the hash "
                    "check: INVALID_KEY, outputs zero");
      records++;
    }

    const mocknvs::Blob garbage[] = {
        mocknvs::Blob(3, 0x55), mocknvs::Blob(SEED_RECORD, 0x00),
        mocknvs::Blob(SEED_RECORD, 0xFF), mocknvs::Blob(good.size(), 0xFF)};
    for (size_t i = 0; i < sizeof(garbage) / sizeof(garbage[0]); i++) {
      record() = garbage[i];
      expect(Loaded<Store>().failed(NvsError::INVALID_RECORD),
             describe(what + ": something else under the key is rejected",
                      "case", static_cast<long>(i)));
      records++;
    }

    record() = good;
    expect(Loaded<Store>().is(a), what + ": control: the record itself loads");
  }
  return records;
}

/***************** A record written for another parameter set **************/

template <typename Writer, typename Reader>
static void otherLevel(const char *what) {
  typedef typename Reader::Key R;
  const Identity<typename Writer::Key> a(0);
  tally().current = what;
  for (int f = 0; f < FORMATS; f++) {
    const std::string name = formatNames[f];
    nvs().reset();
    expect(save<Writer>(static_cast<Format>(f), a), name + ": setup");
    Buf pk(R::PUBLIC_KEY_SIZE, 0xA5);
    NvsError error = NvsError::OK;
    expect(Loaded<Reader>().failed(NvsError::WRONG_PARAMETER_SET),
           name + ": loadKeypair reports WRONG_PARAMETER_SET, outputs zero");
    expect(!Reader::loadPublicKey(NS, pk.data(), &error) &&
               error == NvsError::WRONG_PARAMETER_SET && pk.allZero(),
           name + ": loadPublicKey reports WRONG_PARAMETER_SET, output zero");
    expect(Reader::hasKeypair(NS) && Loaded<Writer>().is(a),
           name + ": and it is still there for its own parameter set");
  }
}

/************************ Interrupted saves and erases *********************/

enum Start { START_EMPTY, START_SEED, START_SECRET_KEY, STARTS };
static const char *const startNames[STARTS] = {
    "an empty namespace", "a seed record", "a secret-key record"};
enum Op { OP_SAVE_SEED, OP_SAVE_KEYPAIR, OP_GENERATE_AND_SAVE, OP_ERASE, OPS };
static const char *const opNames[OPS] = {"saveSeed", "saveKeypair",
                                         "generateAndSave", "eraseKeypair"};

/*
 * Every save and the erase, over every kind of content, cut off after each
 * of its storage operations in turn: after 0 of them, after 1, and so on
 * until the operation runs to its end. Each time the power comes back and
 * the namespace is loaded.
 *
 * Returns the number of cut points.
 */
template <typename Store>
static int cuts() {
  typedef typename Store::Key K;
  const Identity<K> a(0), b(1);
  int points = 0;

  for (int start = 0; start < STARTS; start++) {
    for (int op = 0; op < OPS; op++) {
      const std::string what =
          std::string(opNames[op]) + " over " + startNames[start];
      /* What the operation does to the storage when nothing stops it. */
      const int expected = op == OP_ERASE && start == START_EMPTY ? 0 : 1;
      bool completed = false;
      for (int cut = 0; !completed; cut++) {
        if (cut > 8) {
          expect(false, what + ": never runs to its end");
          break;
        }
        nvs().reset();
        if (start != START_EMPTY) {
          expect(save<Store>(start == START_SEED ? SEED : SECRET_KEY, a) &&
                     Loaded<Store>().is(a),
                 what + ": setup");
        }
        nvs().clearFaults();
        nvs().cutAfter = cut;

        bool ok = false, outputs = true;
        switch (op) {
          case OP_SAVE_SEED:
            ok = save<Store>(SEED, b);
            break;
          case OP_SAVE_KEYPAIR:
            ok = save<Store>(SECRET_KEY, b);
            break;
          case OP_GENERATE_AND_SAVE: {
            const Generated<Store> g(b);
            ok = g.ok;
            outputs = g.ok ? g.is(b) : g.pk.allZero() && g.sk.allZero();
            break;
          }
          default:
            ok = Store::eraseKeypair(NS);
            break;
        }
        const int carried = nvs().operations;
        completed = carried < cut;
        nvs().clearFaults(); /* the power is back */

        const Loaded<Store> after;
        const bool has = Store::hasKeypair(NS);
        const bool nothing =
            after.failed(NvsError::NOT_FOUND) && !has && !stored();
        const bool previous =
            start == START_EMPTY ? nothing : after.is(a) && has;
        const bool next = op == OP_ERASE ? nothing : after.is(b) && has;
        const std::string at =
            completed ? what + " (not cut)"
                      : describe(what, "cut after storage operation", cut);

        expect(previous || next,
               at + ": what loads is the previous key pair or the new one, "
                    "byte by byte");
        expect(outputs, at + ": the outputs are the new key pair on success "
                             "and zero on failure");
        if (ok) {
          expect(next, at + ": it reported success, so what loads is the new "
                            "one");
        }
        if (cut == 0) {
          expect(previous && carried == 0 && (ok == (expected == 0)),
                 at + ": nothing was written, and it says so");
        }
        if (completed) {
          expect(ok && next && carried == expected,
                 describe(at + ": succeeds, the new one loads, and it took "
                               "the storage operations expected",
                          "operations", carried));
        } else {
          points++;
        }
      }
    }
  }
  return points;
}

/*
 * What NVS promises never to show: a record whose first n bytes are the new
 * one and whose rest is the old one. If it ever did, the result must be one
 * of the two key pairs, whole, or no key pair at all.
 *
 * Returns the number of records tried.
 */
template <typename Store>
static int torn() {
  typedef typename Store::Key K;
  const Identity<K> a(0), b(1);
  const size_t secretPart = K::SECRET_KEY_SIZE - K::PUBLIC_KEY_SIZE - 64;
  int records = 0;

  for (int f = 0; f < FORMATS; f++) {
    const Format format = static_cast<Format>(f);
    const std::string what = formatNames[f];
    nvs().reset();
    const size_t size =
        HEADER + (format == SEED ? K::SEED_SIZE : K::SECRET_KEY_SIZE) + CRC;
    if (!expect(save<Store>(format, a) && stored() && record().size() == size,
                what + ": setup")) {
      continue;
    }
    const mocknvs::Blob before = record();
    if (!expect(save<Store>(format, b) && stored() && record().size() == size,
                what + ": setup")) {
      continue;
    }
    const mocknvs::Blob after = record();

    int tried = 0, asOld = 0, asNew = 0, rejected = 0;
    for (size_t n = 0; n <= size; n++) {
      /* Every split of a seed record. Of a secret-key record, the splits
       * near both ends, one in 13 in between, and the ones between the
       * parts of a secret key, where a mix would pass the hash check. */
      const bool boundary = n == HEADER + secretPart ||
                            n == HEADER + K::SECRET_KEY_SIZE - 64 ||
                            n == HEADER + K::SECRET_KEY_SIZE - 32 ||
                            n == HEADER + K::SECRET_KEY_SIZE;
      if (format == SECRET_KEY && n > 16 && n + 8 < size && n % 13 != 0 &&
          !boundary) {
        continue;
      }
      mocknvs::Blob mix(after.begin(), after.begin() + n);
      mix.insert(mix.end(), before.begin() + n, before.end());
      record() = mix;
      const Loaded<Store> loaded;
      tried++;
      if (loaded.is(a)) {
        asOld++;
      } else if (loaded.is(b)) {
        asNew++;
      } else if (loaded.failed(NvsError::INVALID_RECORD)) {
        rejected++;
      }
    }
    expect(asOld + asNew + rejected == tried,
           describe(what + ": a mix of two records loads as one of the two "
                           "key pairs, whole, or not at all",
                    "records tried", tried));
    /* The header is the same in both, so the first splits are the old
     * record; only the last one is the new record. */
    expect(asOld == HEADER + 1 && asNew == 1 && rejected == tried - HEADER - 2,
           describe(what + ": only the two records themselves load",
                    "mixes rejected", rejected));
    records += tried;
  }
  return records;
}

/************************ Writes that go wrong *****************************/

template <typename Store>
static void putFaults() {
  typedef typename Store::Key K;
  const Identity<K> a(0), b(1);
  enum After { PREVIOUS, NEW, UNREADABLE };
  struct Way {
    mocknvs::PutFault fault;
    const char *what;
    After after;
  };
  const Way ways[] = {
      {mocknvs::PUT_REFUSED, "NVS refuses the write", PREVIOUS},
      {mocknvs::PUT_DONE_BUT_REPORTED,
       "NVS makes the write and reports a failure", NEW},
      {mocknvs::PUT_DROPPED, "NVS reports a write it did not make", PREVIOUS},
      {mocknvs::PUT_CORRUPTED, "NVS stores a flipped bit", UNREADABLE},
      {mocknvs::PUT_TRUNCATED, "NVS stores one byte less", UNREADABLE}};

  for (size_t w = 0; w < sizeof(ways) / sizeof(ways[0]); w++) {
    for (int op = OP_SAVE_SEED; op <= OP_GENERATE_AND_SAVE; op++) {
      const std::string what = std::string(ways[w].what) + ", " + opNames[op];
      nvs().reset();
      expect(save<Store>(SEED, a), what + ": setup");
      nvs().clearFaults();
      nvs().putFault = ways[w].fault;
      nvs().putFaultOnCall = 1;

      bool ok = false, wiped = true;
      NvsError error = NvsError::OK;
      if (op == OP_GENERATE_AND_SAVE) {
        const Generated<Store> g(b);
        ok = g.ok;
        error = g.error;
        wiped = g.pk.allZero() && g.sk.allZero();
      } else {
        ok = save<Store>(op == OP_SAVE_SEED ? SEED : SECRET_KEY, b, &error);
      }
      const int calls = nvs().putCalls;
      nvs().clearFaults();

      expect(!ok && error == NvsError::WRITE_FAILED && wiped && calls == 1,
             what + ": reported as WRITE_FAILED, outputs zero");
      const Loaded<Store> after;
      const bool right =
          ways[w].after == PREVIOUS
              ? after.is(a)
              : ways[w].after == NEW
                    ? after.is(b)
                    : after.failed(NvsError::INVALID_RECORD);
      expect(right, what + (ways[w].after == PREVIOUS
                                ? ": the previous key pair loads"
                                : ways[w].after == NEW
                                      ? ": the new key pair loads"
                                      : ": what NVS kept is rejected"));
    }
  }
}

/******************************* Free space ********************************/

/* seedNeeds and keyNeeds: the free entries a record of each format needs,
 * the page NVS keeps for itself included. Written out by the caller, from
 * the sizes of the records. */
template <typename Store>
static void space(size_t seedNeeds, size_t keyNeeds) {
  typedef typename Store::Key K;
  const Identity<K> a(0), b(1);
  const size_t needs[FORMATS] = {seedNeeds, keyNeeds};
  NvsError error = NvsError::OK;

  for (int f = 0; f < FORMATS; f++) {
    const Format format = static_cast<Format>(f);
    const std::string what = formatNames[f];
    nvs().reset();
    nvs().data.emplace(NS, mocknvs::Namespace());

    setFree(needs[f] - 1);
    nvs().clearFaults();
    expect(!save<Store>(format, a, &error) && error == NvsError::NO_SPACE &&
               nvs().putCalls == 0 && !stored(),
           what + ": one entry short, it is refused with NO_SPACE and the "
                  "write is not tried");
    setFree(needs[f]);
    expect(save<Store>(format, a, &error) && error == NvsError::OK &&
               nvs().refusedForSpace == 0 && Loaded<Store>().is(a),
           what + ": with exactly the entries it needs, it is written");

    /* A replacement needs the same room again: the old record is still
     * there while the new one is written. */
    setFree(needs[f] - 1);
    nvs().clearFaults();
    expect(!save<Store>(format, b, &error) && error == NvsError::NO_SPACE &&
               nvs().putCalls == 0 && Loaded<Store>().is(a),
           what + ": a replacement one entry short is refused and the "
                  "previous key pair stays");
    setFree(needs[f]);
    expect(save<Store>(format, b, &error) && error == NvsError::OK &&
               nvs().refusedForSpace == 0 && Loaded<Store>().is(b),
           what + ": a replacement with exactly the entries it needs is "
                  "written");
  }

  setFree(seedNeeds - 1);
  nvs().clearFaults();
  const Generated<Store> refused(a);
  expect(refused.failed(NvsError::NO_SPACE) && nvs().putCalls == 0 &&
             Loaded<Store>().is(b),
         "generateAndSave without room: NO_SPACE, outputs zero, the "
         "previous key pair stays");

  nvs().reset();
  nvs().data.emplace(NS, mocknvs::Namespace());
  setFree(seedNeeds);
  nvs().clearFaults();
  expect(!save<Store>(SECRET_KEY, a, &error) && error == NvsError::NO_SPACE &&
             nvs().putCalls == 0,
         "a secret-key record does not fit where a seed record does");
  expect(save<Store>(SEED, a, &error) && Loaded<Store>().is(a),
         "the seed record of the same key pair fits there");
}

/****************** Storage, memory and randomness failing *****************/

enum FaultOp {
  F_SAVE_SEED,
  F_SAVE_KEYPAIR,
  F_GENERATE_AND_SAVE,
  F_LOAD_SEED,
  F_LOAD_SECRET_KEY,
  F_LOAD_PUBLIC_SEED,
  F_LOAD_PUBLIC_SECRET_KEY,
  FAULT_OPS
};
static const char *const faultOpNames[FAULT_OPS] = {
    "saveSeed",
    "saveKeypair",
    "generateAndSave",
    "loadKeypair of a seed record",
    "loadKeypair of a secret-key record",
    "loadPublicKey of a seed record",
    "loadPublicKey of a secret-key record"};
/* The blocks each one takes from the heap for itself. */
static const int ownBlocks[FAULT_OPS] = {1, 2, 2, 1, 1, 2, 1};

static Format startOf(int op) {
  return op == F_LOAD_SECRET_KEY || op == F_LOAD_PUBLIC_SECRET_KEY ? SECRET_KEY
                                                                   : SEED;
}

struct Outcome {
  bool ok;
  NvsError error;
  bool wiped; /* its outputs are zero; true if it has none */
};

/* Run op: the saves store b, the loads read what is there. */
template <typename Store>
static Outcome run(int op, const Identity<typename Store::Key> &b) {
  typedef typename Store::Key K;
  Outcome o = {false, NvsError::NOT_FOUND, true};
  Buf pk(K::PUBLIC_KEY_SIZE, 0xA5), sk(K::SECRET_KEY_SIZE, 0xA5);
  switch (op) {
    case F_SAVE_SEED:
      o.ok = save<Store>(SEED, b, &o.error);
      break;
    case F_SAVE_KEYPAIR:
      o.ok = save<Store>(SECRET_KEY, b, &o.error);
      break;
    case F_GENERATE_AND_SAVE: {
      const Generated<Store> g(b);
      o.ok = g.ok;
      o.error = g.error;
      o.wiped = g.pk.allZero() && g.sk.allZero();
      break;
    }
    case F_LOAD_SEED:
    case F_LOAD_SECRET_KEY:
      o.ok = Store::loadKeypair(NS, pk.data(), sk.data(), &o.error);
      o.wiped = pk.allZero() && sk.allZero();
      break;
    default:
      o.ok = Store::loadPublicKey(NS, pk.data(), &o.error);
      o.wiped = pk.allZero();
      break;
  }
  return o;
}

/* Returns the allocations made to fail. */
template <typename Store>
static int faults() {
  typedef typename Store::Key K;
  const Identity<K> a(0), b(1);
  NvsError error = NvsError::OK;
  int failedAllocations = 0;

  /* The namespace cannot be opened. */
  nvs().reset();
  expect(save<Store>(SEED, a), "setup");
  nvs().failBegin = true;
  expect(!save<Store>(SEED, b, &error) && error == NvsError::CANNOT_OPEN,
         "saveSeed reports that the namespace cannot be opened");
  expect(!save<Store>(SECRET_KEY, b, &error) && error == NvsError::CANNOT_OPEN,
         "saveKeypair reports that the namespace cannot be opened");
  expect(Generated<Store>(b).failed(NvsError::CANNOT_OPEN),
         "generateAndSave reports that the namespace cannot be opened, "
         "outputs zero");
  expect(!Store::eraseKeypair(NS, &error) && error == NvsError::CANNOT_OPEN,
         "eraseKeypair reports that the namespace cannot be opened");
  expect(Loaded<Store>().failed(NvsError::CANNOT_OPEN) && !Store::hasKeypair(NS),
         "a failed open is distinct from a missing key");
  nvs().clearFaults();
  expect(Loaded<Store>().is(a), "and the key pair is still there");

  for (int phase = 0; phase < 2; phase++) {
    nvs().failLength = phase == 0;
    nvs().failRead = phase == 1;
    Buf pk(K::PUBLIC_KEY_SIZE, 0xA5);
    expect(Loaded<Store>().failed(NvsError::READ_FAILED) &&
               !Store::loadPublicKey(NS, pk.data(), &error) &&
               error == NvsError::READ_FAILED && pk.allZero(),
           "a failed length or data read is distinct from a missing key");
    nvs().clearFaults();
    expect(Loaded<Store>().is(a), "the key survives a read error");
  }
  nvs().wrongType = true;
  expect(Store::hasKeypair(NS) && Loaded<Store>().failed(NvsError::INVALID_RECORD),
         "a non-blob entry is present but invalid");
  nvs().failFind = true;
  expect(Loaded<Store>().failed(NvsError::READ_FAILED),
         "failed type lookup cannot authorize key creation");
  nvs().clearFaults();
  nvs().failStats = true;
  expect(Generated<Store>(b).failed(NvsError::READ_FAILED) &&
             nvs().putCalls == 0 && Loaded<Store>().is(a),
         "a failed space query prevents writing");
  nvs().clearFaults();
  nvs().failCommit = true;
  expect(Generated<Store>(b).failed(NvsError::WRITE_FAILED) &&
             !Store::eraseKeypair(NS, &error) && error == NvsError::ERASE_FAILED,
         "failed commits are reported for both writes and erases");
  nvs().clearFaults();
  nvs().failRead = true;
  expect(Generated<Store>(b).failed(NvsError::WRITE_FAILED),
         "a failed read-back never reports success");
  nvs().clearFaults();
  expect(save<Store>(SEED, a), "restore the original key");
  const mocknvs::Blob good = record();
  record().resize(SEED_RECORD + 1);
  heap().reset();
  heap().failOnCall = 1;
  Buf publicKey(K::PUBLIC_KEY_SIZE, 0xA5);
  expect(!Store::loadPublicKey(NS, publicKey.data(), &error) &&
             error == NvsError::INVALID_RECORD && publicKey.allZero() &&
             heap().calls == 0,
         "an impossible record length is rejected before allocating");
  heap().reset();
  record() = good;

  /* Names NVS does not take: empty, and longer than 15 characters. */
  const char *const names[] = {"", "sixteen_chars_ns"};
  for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
    expect(!save<Store>(SEED, b, &error, names[i]) &&
               error == NvsError::CANNOT_OPEN && !Store::hasKeypair(names[i]) &&
               Loaded<Store>(names[i]).failed(NvsError::CANNOT_OPEN),
           describe("a namespace name NVS does not take is reported, not "
                    "stored under another name",
                    "characters", static_cast<long>(std::strlen(names[i]))));
  }
  expect(save<Store>(SEED, b, &error, "fifteen_chars_n") &&
             Loaded<Store>("fifteen_chars_n").is(b) && Loaded<Store>().is(a),
         "a namespace name of 15 characters works");

  /* The entry cannot be removed. */
  nvs().failRemove = true;
  expect(!Store::eraseKeypair(NS, &error) && error == NvsError::ERASE_FAILED &&
             Store::hasKeypair(NS),
         "an erase that cannot remove the entry reports ERASE_FAILED");
  nvs().clearFaults();
  expect(Loaded<Store>().is(a), "and the key pair is still there");

  /* Every block the classes take for themselves, made to fail in turn. */
  for (int op = 0; op < FAULT_OPS; op++) {
    const std::string what = faultOpNames[op];
    for (int k = 1;; k++) {
      nvs().reset();
      expect(save<Store>(startOf(op), a), what + ": setup");
      heap().reset();
      heap().failOnCall = k;
      const Outcome o = run<Store>(op, b);
      const bool hit = heap().calls >= k;
      heap().reset();
      if (!hit) {
        expect(o.ok && k - 1 == ownBlocks[op],
               describe(what + ": succeeds when none of its own blocks "
                               "fails, and takes as many as expected",
                        "blocks", k - 1));
        break;
      }
      failedAllocations++;
      expect(!o.ok && o.error == NvsError::OUT_OF_MEMORY && o.wiped &&
                 heap().blocks.empty() && Loaded<Store>().is(a),
             describe(what + ": OUT_OF_MEMORY, outputs zero, nothing left "
                             "allocated, the stored key pair untouched",
                      "own block that fails", k));
    }
  }

  /* Every block of working memory the library takes inside them, made to
   * fail in turn. With the working memory on the stack there is none. */
  for (int op = 0; op < FAULT_OPS; op++) {
    const std::string what = faultOpNames[op];
    int failed = 0;
    for (int k = 1;; k++) {
      nvs().reset();
      expect(save<Store>(startOf(op), a), what + ": setup");
      alloc_host_reset(k);
      const Outcome o = run<Store>(op, b);
      const bool hit = alloc_host_calls() >= k;
      alloc_host_reset(0);
      if (!hit) {
        expect(o.ok, what + ": succeeds when no working memory fails");
        break;
      }
      failed++;
      expect(!o.ok && o.error == NvsError::OUT_OF_MEMORY && o.wiped &&
                 alloc_host_outstanding() == 0 && heap().blocks.empty() &&
                 Loaded<Store>().is(a),
             describe(what + ": OUT_OF_MEMORY, outputs zero, nothing left "
                             "allocated, the stored key pair untouched",
                      "block of working memory that fails", k));
    }
#if defined(MLKEM_ESP32_USE_STACK)
    expect(failed == 0, what + ": no working memory comes from the heap");
#else
    /* Only saveSeed does no cryptography. */
    expect((failed > 0) == (op != F_SAVE_SEED),
           describe(what + ": working memory made to fail", "blocks", failed));
#endif
    failedAllocations += failed;
  }

  /* The random source fails: the default one, then a registered one. */
  for (int registered = 0; registered < 2; registered++) {
    const std::string what =
        registered ? "a registered source that fails" : "the default source "
                                                        "failing";
    nvs().reset();
    expect(save<Store>(SEED, a), what + ": setup");
    for (int op = 0; op < 2; op++) {
      Buf pk(K::PUBLIC_KEY_SIZE, 0xA5), sk(K::SECRET_KEY_SIZE, 0xA5);
      nvs().clearFaults();
      rng_host_reset();
      if (registered) {
        mlkem::setRandomSource(failingSource);
      } else {
        rng_host_fail_on(1);
      }
      error = NvsError::OK;
      const bool ok =
          op == 0 ? Store::generateAndSave(NS, pk.data(), sk.data(), &error)
                  : save<Store>(SECRET_KEY, b, &error);
      mlkem::setRandomSource(nullptr);
      rng_host_reset();
      expect(!ok && error == NvsError::RANDOM_FAILED && nvs().putCalls == 0 &&
                 (op == 1 || (pk.allZero() && sk.allZero())),
             what + (op == 0 ? ", generateAndSave: RANDOM_FAILED, outputs "
                               "zero, nothing written"
                             : ", saveKeypair: RANDOM_FAILED, nothing "
                               "written"));
    }
    expect(Loaded<Store>().is(a), what + ": the key pair is still there");
  }
  return failedAllocations;
}

/********************************* Memory **********************************/

/* The most heap the classes hold for themselves at once, per operation.
 * Returns the largest figure. */
template <typename Store>
static size_t memory() {
  typedef typename Store::Key K;
  const Identity<K> a(0), b(1);
  const size_t pk = K::PUBLIC_KEY_SIZE, sk = K::SECRET_KEY_SIZE;
  const size_t keyRecord = HEADER + sk + CRC;
  const size_t check = pk + 2 * K::SHARED_SECRET_SIZE;
  const size_t expected[FAULT_OPS] = {
      SEED_RECORD,
      check > keyRecord ? check : keyRecord,
      K::SEED_SIZE + SEED_RECORD,
      SEED_RECORD,
      keyRecord,
      sk + SEED_RECORD,
      keyRecord};
  size_t largest = 0;
  for (int op = 0; op < FAULT_OPS; op++) {
    nvs().reset();
    expect(save<Store>(startOf(op), a), "setup");
    heap().reset();
    const Outcome o = run<Store>(op, b);
    const size_t peak = heap().peak;
    expect(o.ok && peak == expected[op],
           describe(std::string(faultOpNames[op]) +
                        ": holds the heap of its own that the test expects",
                    "bytes", static_cast<long>(peak)));
    if (peak > largest) {
      largest = peak;
    }
  }
  return largest;
}

/******************************** The run **********************************/

template <typename Store>
static void level(const char *name, unsigned parameterSet,
                  const uint8_t *seedRecordCrc, size_t keyNeeds) {
  const int checks = tally().checks, failures = tally().failures;
  tally().current = name;

  format<Store>(parameterSet, seedRecordCrc);
  basics<Store>();
  lengths<Store>();
  refusals<Store>();
  const int records = damaged<Store>(parameterSet);
  const int points = cuts<Store>();
  const int mixes = torn<Store>();
  putFaults<Store>();
  /* A seed record: 78 bytes are 3 entries of data, and with two chunk
   * headers, the index and the 126 entries NVS keeps, 132. */
  space<Store>(132, keyNeeds);
  const int allocations = faults<Store>();
  const size_t heapPeak = memory<Store>();

  std::printf("  [%s] %s: %d checks\n",
              tally().failures == failures ? "PASS" : "FAIL", name,
              tally().checks - checks);
  std::printf("         %d cut points in %d saves and erases, %d damaged "
              "records, %d mixes of two records,\n",
              points, static_cast<int>(STARTS) * OPS, records, mixes);
  std::printf("         %d allocations made to fail; at most %lu bytes of "
              "heap of its own\n",
              allocations, static_cast<unsigned long>(heapPeak));
}

static void crc() {
  tally().current = "CRC-32";
  const uint8_t check[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  expect(mlkem::nvs_detail::crc32(check, 9) == 0xCBF43926u &&
             referenceCrc(check, 9) == 0xCBF43926u,
         "the check value of CRC-32, in the classes and in the test");
  expect(mlkem::nvs_detail::crc32(check + 4, 5,
                                  mlkem::nvs_detail::crc32(check, 4)) ==
             0xCBF43926u,
         "a CRC continued from a first part is the CRC of the whole");
  expect(mlkem::nvs_detail::crc32(check, 0) == 0, "the CRC of nothing is 0");
}

static void namespaces() {
  tally().current = "namespaces";
  const Identity<MLKEM512_NVS::Key> a(0), c(1);
  const Identity<MLKEM1024_NVS::Key> b(1);
  nvs().reset();
  expect(save<MLKEM512_NVS>(SEED, a, nullptr, "first") &&
             save<MLKEM1024_NVS>(SECRET_KEY, b, nullptr, "second") &&
             save<MLKEM512_NVS>(SECRET_KEY, c, nullptr, "third"),
         "three key pairs in three namespaces");
  expect(Loaded<MLKEM512_NVS>("first").is(a) &&
             Loaded<MLKEM1024_NVS>("second").is(b) &&
             Loaded<MLKEM512_NVS>("third").is(c),
         "each namespace holds its own");
  expect(MLKEM512_NVS::eraseKeypair("first") &&
             !MLKEM512_NVS::hasKeypair("first") &&
             Loaded<MLKEM1024_NVS>("second").is(b) &&
             Loaded<MLKEM512_NVS>("third").is(c),
         "erasing one leaves the others");
}

static void errorTexts() {
  tally().current = "error texts";
  const NvsError all[] = {
      NvsError::OK,           NvsError::INVALID_LENGTH,
      NvsError::CANNOT_OPEN,  NvsError::NOT_FOUND,
      NvsError::INVALID_RECORD, NvsError::WRONG_PARAMETER_SET,
      NvsError::INVALID_KEY,  NvsError::NO_SPACE,
      NvsError::WRITE_FAILED, NvsError::ERASE_FAILED,
      NvsError::OUT_OF_MEMORY, NvsError::RANDOM_FAILED, NvsError::READ_FAILED};
  const size_t count = sizeof(all) / sizeof(all[0]);
  bool distinct = true;
  for (size_t i = 0; i < count; i++) {
    const std::string text = mlkem::nvsErrorText(all[i]);
    if (text.empty() || text == "unknown") {
      distinct = false;
    }
    for (size_t j = 0; j < i; j++) {
      if (text == mlkem::nvsErrorText(all[j])) {
        distinct = false;
      }
    }
  }
  expect(distinct && count == 13, "every reason has a text of its own");
  expect(std::string(mlkem::nvsErrorText(static_cast<NvsError>(200))) ==
             "unknown",
         "a value that is no reason gives \"unknown\"");
}

int main() {
  /* The last four bytes of the seed record of the first key pair, whose
   * seed is the bytes 0 to 63: zlib.crc32() of the 74 bytes before them,
   * little-endian. */
  static const uint8_t crc512[CRC] = {0xbd, 0x0d, 0x70, 0x9a};
  static const uint8_t crc768[CRC] = {0xe5, 0xe9, 0x31, 0x17};
  static const uint8_t crc1024[CRC] = {0xef, 0x58, 0x16, 0x03};

  crc();
  /* The entries a secret-key record needs: its 1646, 2414 or 3182 bytes
   * are 52, 76 or 100 entries of data; plus two chunk headers, the index
   * and the 126 entries NVS keeps. */
  level<MLKEM512_NVS>("ML-KEM-512", 512, crc512, 181);
  level<MLKEM768_NVS>("ML-KEM-768", 768, crc768, 205);
  level<MLKEM1024_NVS>("ML-KEM-1024", 1024, crc1024, 229);

  otherLevel<MLKEM512_NVS, MLKEM768_NVS>("an ML-KEM-512 record read as 768");
  otherLevel<MLKEM512_NVS, MLKEM1024_NVS>("an ML-KEM-512 record read as 1024");
  otherLevel<MLKEM768_NVS, MLKEM512_NVS>("an ML-KEM-768 record read as 512");
  otherLevel<MLKEM768_NVS, MLKEM1024_NVS>("an ML-KEM-768 record read as 1024");
  otherLevel<MLKEM1024_NVS, MLKEM512_NVS>("an ML-KEM-1024 record read as 512");
  otherLevel<MLKEM1024_NVS, MLKEM768_NVS>("an ML-KEM-1024 record read as 768");
  namespaces();
  errorTexts();

  /* Over the whole run. */
  tally().current = "heap of the classes";
  expect(heap().otherCaps == 0,
         describe("every block was asked from internal RAM",
                  "blocks asked otherwise", heap().otherCaps));
  expect(heap().dirtyFrees == 0,
         describe("every block was zero when it was released",
                  "blocks released with content", heap().dirtyFrees));
  expect(heap().blocks.empty() && heap().unknownFrees == 0 &&
             alloc_host_outstanding() == 0,
         "nothing is left allocated");
#if defined(MLKEM_ESP32_USE_STACK)
  std::printf("  [note] stack build: the library takes no working memory "
              "from the heap; the classes still take their own blocks\n");
#endif
  return verdict();
}
