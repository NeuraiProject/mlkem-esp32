/*
 * MLKEM_NVS.h - persistent key storage in NVS, shared by all levels
 *
 * mlkem::Nvs<L> stores one ML-KEM key pair per NVS namespace. MLKEM512_NVS.h,
 * MLKEM768_NVS.h and MLKEM1024_NVS.h name the three parameter sets; include
 * those in a sketch.
 *
 * What is stored
 * --------------
 * One blob per namespace, under the key "mlkem_key". It holds either
 *
 * - the 64-byte seed of the key pair, for keys made by generateAndSave() or
 *   stored with saveSeed(): the values d and z of FIPS 203, Algorithm 16, one
 *   after the other, which is the "coins" input of mlkem-native's
 *   keypair_derand; or
 * - the secret key, for keys stored with saveKeypair(), which have no seed
 *   to store.
 *
 * The public key is never stored on its own. Loading gives it back: from a
 * seed by generating the key pair again, from a secret key by copying out
 * the public key it carries.
 *
 * The record, all fields little-endian:
 *
 *   offset   size   field
 *   0        4      magic: 'M' 'L' 'K' 'K'
 *   4        1      format version: 1
 *   5        1      content: 1 = seed, 2 = secret key
 *   6        2      parameter set: 512, 768 or 1024
 *   8        2      payload length n
 *   10       n      payload
 *   10 + n   4      CRC-32 (IEEE 802.3) of bytes 0 to 9 + n
 *
 *                              record size, bytes
 *   seed                         78
 *   secret key, ML-KEM-512     1646
 *   secret key, ML-KEM-768     2414
 *   secret key, ML-KEM-1024    3182
 *
 * What is checked
 * ---------------
 * - Lengths, as everywhere in this library: a key or a seed comes with its
 *   length, and a wrong one is refused before anything else is done.
 * - saveKeypair() stores a pair only after the checks of FIPS 203, section
 *   7.1, that can be made without the seed: the secret key passes the hash
 *   check of section 7.3 and carries exactly the public key given, which
 *   passes the modulus check of section 7.2; and a secret made with the
 *   public key is recovered with the secret key (pairwise consistency, done
 *   the way mlkem-native's own test does it, mlk_check_pct in kem.c).
 * - A record that is loaded must have the layout above, with a CRC that
 *   matches. A secret key that is loaded then passes the hash check before
 *   it is given out.
 *
 * The hash check does not cover z, the last 32 bytes of a secret key, which
 * ML-KEM uses only to answer an invalid ciphertext, and no other check can
 * validate it either: any 32 bytes are a valid z. saveKeypair() therefore
 * stores the z it is given, and in storage z is protected by the CRC alone.
 * The CRC detects damage, not tampering: whoever can write the flash can
 * write a record that passes.
 *
 * Interrupted and failed saves
 * ----------------------------
 * A save writes one blob and verifies it by reading it back. A failed
 * or interrupted replacement can leave the old key, the new key or no
 * usable key. See docs/nvs-format.md for observed failures on real flash.
 *
 * Before writing, the free NVS entries are compared with what the record
 * needs next to the one it replaces. If there are not enough, nothing is
 * written. This is an estimate, made to keep away from writes that cannot
 * fit; NVS has the last word, and its refusal is reported as WRITE_FAILED.
 *
 * What NVS does not give
 * ----------------------
 * - Confidentiality. NVS is plain flash unless NVS encryption is enabled,
 *   and ESP32 flash encryption does not cover it. Without it, whoever can
 *   read the flash can read the key.
 * - Secure erase. eraseKeypair() removes the entry; the bytes stay in flash
 *   until NVS reuses the page. The same holds for the record a save
 *   replaces.
 *
 * Rules
 * -----
 * - Every function but hasKeypair() returns true on success and false on
 *   failure, and takes an optional last argument, mlkem::NvsError *, that
 *   receives the reason. The compiler warns when a result is ignored.
 * - When a function fails, all its output buffers are zero.
 * - Not synchronized: do not use the same namespace from two tasks at once.
 * - These functions use up to 3,246 bytes for their own buffers when loading
 *   a public key from an ML-KEM-1024 seed. They use internal heap in every build,
 *   including MLKEM_ESP32_USE_STACK, and wipe buffers before release.
 *   The key generation, encapsulation and decapsulation they run take the
 *   working memory those operations always take.
 *
 * Requires the ESP-IDF NVS API included in the ESP32 Arduino core.
 *
 * Copyright (c) Asimov / NeuraiProject
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef MLKEM_NVS_H
#define MLKEM_NVS_H

#include <esp_heap_caps.h>
#include <esp_idf_version.h>
#include <nvs.h>
#if ESP_IDF_VERSION < ESP_IDF_VERSION_VAL(5, 3, 0)
#include <Preferences.h>
#endif
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "MLKEM.h"

namespace mlkem {

/* Why an NVS operation failed. */
enum class NvsError : uint8_t {
  OK = 0,
  INVALID_LENGTH,      /* a key or seed given has the wrong length */
  CANNOT_OPEN,         /* the namespace could not be opened */
  NOT_FOUND,           /* no key is stored in the namespace */
  INVALID_RECORD,      /* the stored data is damaged or of an unknown format */
  WRONG_PARAMETER_SET, /* the stored key belongs to another parameter set */
  INVALID_KEY,         /* the key is malformed, or pk and sk do not match */
  NO_SPACE,            /* not enough free NVS entries; nothing was written */
  WRITE_FAILED,        /* NVS refused the write, or read back something else */
  ERASE_FAILED,        /* the entry could not be removed */
  OUT_OF_MEMORY,       /* not enough heap for the operation */
  RANDOM_FAILED,       /* the random source failed */
  READ_FAILED          /* NVS could not read the entry */
};

inline const char *nvsErrorText(NvsError error) {
  switch (error) {
    case NvsError::OK: return "ok";
    case NvsError::INVALID_LENGTH: return "key or seed of the wrong length";
    case NvsError::CANNOT_OPEN: return "cannot open the NVS namespace";
    case NvsError::NOT_FOUND: return "no key stored";
    case NvsError::INVALID_RECORD: return "stored record is damaged or unknown";
    case NvsError::WRONG_PARAMETER_SET: return "stored key is for another ML-KEM parameter set";
    case NvsError::INVALID_KEY: return "key is malformed or pk and sk do not match";
    case NvsError::NO_SPACE: return "not enough free NVS entries";
    case NvsError::WRITE_FAILED: return "NVS write failed";
    case NvsError::ERASE_FAILED: return "NVS erase failed";
    case NvsError::OUT_OF_MEMORY: return "out of memory";
    case NvsError::RANDOM_FAILED: return "random source failed";
    case NvsError::READ_FAILED: return "NVS read failed";
  }
  return "unknown";
}

namespace nvs_detail {

/* Record layout; see the top of this file. */
static const char RECORD_KEY[] = "mlkem_key";
static const uint8_t MAGIC[4] = {'M', 'L', 'K', 'K'};
static const uint8_t FORMAT_VERSION = 1;
static const uint8_t TYPE_SEED = 1;
static const uint8_t TYPE_SECRET_KEY = 2;
static const size_t HEADER_BYTES = 10;
static const size_t CRC_BYTES = 4;

/* NVS keeps one page of 126 entries free for itself, and counts it among
 * the free entries it reports (nvs_get_stats() in ESP-IDF). */
static const size_t NVS_RESERVED_ENTRIES = 126;

/* The 32-byte entries a blob of this size can take: its data, one header
 * for each of its chunks and one index. Records are smaller than a page, so
 * NVS writes them as one chunk, or as two when the page in use does not
 * have room for all of it. */
inline size_t entriesFor(size_t bytes) { return (bytes + 31) / 32 + 2 + 1; }

/* CRC-32 (IEEE 802.3), bit by bit: records are small and rarely written.
 * crc is the CRC of what came before, 0 at the start. */
inline uint32_t crc32(const uint8_t *data, size_t len, uint32_t crc = 0) {
  crc = ~crc;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; bit++) {
      crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
  }
  return ~crc;
}

inline uint32_t readLe32(const uint8_t *p) {
  return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 |
         static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
}

inline size_t readLe16(const uint8_t *p) {
  return static_cast<size_t>(p[0]) | static_cast<size_t>(p[1]) << 8;
}

/* The secret key size of a parameter set; 0 if it is not one. */
inline size_t secretKeyBytes(size_t parameterSet) {
  switch (parameterSet) {
    case 512: return MLKEM512_SECRETKEYBYTES;
    case 768: return MLKEM768_SECRETKEYBYTES;
    case 1024: return MLKEM1024_SECRETKEYBYTES;
  }
  return 0;
}

/* Keep the NVS error codes so a failed read cannot look like first boot. */
class Namespace {
 public:
  Namespace(const char *ns, nvs_open_mode_t mode) : name_(ns) {
    if (ns == nullptr || *ns == '\0' || strlen(ns) > 15) {
      status = NvsError::CANNOT_OPEN;
      return;
    }
    esp_err_t err = nvs_open(name_, mode, &handle);
    if (err == ESP_OK) {
      status = NvsError::OK;
    } else if (mode == NVS_READONLY && err == ESP_ERR_NVS_NOT_FOUND) {
      status = NvsError::NOT_FOUND;
    } else {
      status = NvsError::CANNOT_OPEN;
    }
  }

  ~Namespace() {
    if (status == NvsError::OK) {
      nvs_close(handle);
    }
  }
  Namespace(const Namespace &) = delete;
  Namespace &operator=(const Namespace &) = delete;

  NvsError recordLength(size_t &len) const {
    esp_err_t err = nvs_get_blob(handle, RECORD_KEY, nullptr, &len);
    if (err == ESP_OK) return NvsError::OK;
    if (err == ESP_ERR_NVS_TYPE_MISMATCH) return NvsError::INVALID_RECORD;
    if (err != ESP_ERR_NVS_NOT_FOUND) return NvsError::READ_FAILED;

    /* Some cores report NOT_FOUND for a key of another type. Confirm
     * absence independently before the caller can treat this as first boot. */
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 3, 0)
    nvs_type_t type;
    err = nvs_find_key(handle, RECORD_KEY, &type);
    if (err == ESP_ERR_NVS_NOT_FOUND) return NvsError::NOT_FOUND;
    if (err != ESP_OK || type == NVS_TYPE_BLOB) return NvsError::READ_FAILED;
    return NvsError::INVALID_RECORD;
#else
    /* Older cores have no nvs_find_key(). Preferences probes each type. */
    Preferences prefs;
    if (!prefs.begin(name_, true)) return NvsError::CANNOT_OPEN;
    return prefs.isKey(RECORD_KEY) ? NvsError::INVALID_RECORD
                                   : NvsError::NOT_FOUND;
#endif
  }

  nvs_handle_t handle;
  NvsError status;

 private:
  const char *name_;
};

/* A block of internal RAM, where secrets belong rather than in external
 * PSRAM, that is wiped before it is released. */
class SecretBuffer {
 public:
  explicit SecretBuffer(size_t size)
      : data_(static_cast<uint8_t *>(heap_caps_malloc(
            size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT))),
        size_(size) {}
  ~SecretBuffer() {
    if (data_ != nullptr) {
      secureZero(data_, size_);
      heap_caps_free(data_);
    }
  }
  SecretBuffer(const SecretBuffer &) = delete;
  SecretBuffer &operator=(const SecretBuffer &) = delete;

  uint8_t *data() { return data_; }
  bool ok() const { return data_ != nullptr; }

 private:
  uint8_t *data_;
  size_t size_;
};

} /* namespace nvs_detail */

template <unsigned L>
class Nvs {
 public:
  typedef Variant<L> Key;

  /*
   * Generate a new key pair and store it, as its seed, in one step. It
   * replaces whatever the namespace held.
   *
   * ns: NVS namespace, 1 to 15 characters, e.g. "mlkem"
   * pk: output buffer of PUBLIC_KEY_SIZE bytes
   * sk: output buffer of SECRET_KEY_SIZE bytes
   *
   * Asks the random source for 64 bytes, once, as generateKeypair() does.
   *
   * Returns true if the key pair was generated and stored. Otherwise both
   * buffers are zero. For the possible states of the record see
   * "Interrupted and failed saves" at the top of this file.
   */
  MLKEM_ESP32_MUST_CHECK
  static bool generateAndSave(const char *ns, uint8_t *pk, uint8_t *sk,
                              NvsError *error = nullptr) {
    NvsError result = generate(ns, pk, sk);
    if (result != NvsError::OK) {
      secureZero(pk, Key::PUBLIC_KEY_SIZE);
      secureZero(sk, Key::SECRET_KEY_SIZE);
    }
    return report(result, error);
  }

  /*
   * Store a key pair as its seed. Use it for keys made with
   * generateKeypairFromSeed(). The seed is as secret as the secret key.
   *
   * seed:    the seed, SEED_SIZE bytes
   * seedlen: length of seed; anything but SEED_SIZE is refused
   *
   * Returns true on success.
   */
  MLKEM_ESP32_MUST_CHECK
  static bool saveSeed(const char *ns, const uint8_t *seed, size_t seedlen,
                       NvsError *error = nullptr) {
    if (seedlen != Key::SEED_SIZE) {
      return report(NvsError::INVALID_LENGTH, error);
    }
    return report(store(ns, nvs_detail::TYPE_SEED, seed, seedlen), error);
  }

  /*
   * Store a key pair that has no seed, as its secret key. It replaces
   * whatever the namespace held.
   *
   * pk:    public key
   * pklen: length of pk; anything but PUBLIC_KEY_SIZE is refused
   * sk:    secret key
   * sklen: length of sk; anything but SECRET_KEY_SIZE is refused
   *
   * The pair is checked first, as described at the top of this file, and
   * refused with INVALID_KEY if pk is not the public key of sk or the two
   * do not work together. The check encapsulates, so it asks the random
   * source for 32 bytes, once. Only the secret key is written.
   *
   * Returns true on success.
   */
  MLKEM_ESP32_MUST_CHECK
  static bool saveKeypair(const char *ns, const uint8_t *pk, size_t pklen,
                          const uint8_t *sk, size_t sklen,
                          NvsError *error = nullptr) {
    NvsError result = checkPair(pk, pklen, sk, sklen);
    if (result == NvsError::OK) {
      result = store(ns, nvs_detail::TYPE_SECRET_KEY, sk, sklen);
    }
    return report(result, error);
  }

  /*
   * Load the key pair stored in a namespace.
   *
   * pk: output buffer of PUBLIC_KEY_SIZE bytes
   * sk: output buffer of SECRET_KEY_SIZE bytes
   *
   * Returns true if a valid key pair was loaded. Otherwise both buffers are
   * zero. NOT_FOUND means NVS reported a missing namespace or key.
   * Opening or reading the namespace can also fail with CANNOT_OPEN or
   * READ_FAILED. Do not generate a replacement on those errors.
   */
  MLKEM_ESP32_MUST_CHECK
  static bool loadKeypair(const char *ns, uint8_t *pk, uint8_t *sk,
                          NvsError *error = nullptr) {
    NvsError result = load(ns, pk, sk);
    if (result != NvsError::OK) {
      secureZero(pk, Key::PUBLIC_KEY_SIZE);
      secureZero(sk, Key::SECRET_KEY_SIZE);
    }
    return report(result, error);
  }

  /*
   * Load only the public key.
   *
   * pk: output buffer of PUBLIC_KEY_SIZE bytes
   *
   * Returns true on success. Otherwise pk is zero.
   */
  MLKEM_ESP32_MUST_CHECK
  static bool loadPublicKey(const char *ns, uint8_t *pk,
                            NvsError *error = nullptr) {
    NvsError result = load(ns, pk, nullptr);
    if (result != NvsError::OK) {
      secureZero(pk, Key::PUBLIC_KEY_SIZE);
    }
    return report(result, error);
  }

  /*
   * Check for an entry without validating it. Also returns false on I/O
   * errors. Use loadKeypair() to decide whether to create a key.
   */
  static bool hasKeypair(const char *ns) {
    nvs_detail::Namespace storage(ns, NVS_READONLY);
    if (storage.status != NvsError::OK) {
      return false;
    }
    size_t len = 0;
    NvsError result = storage.recordLength(len);
    return result == NvsError::OK || result == NvsError::INVALID_RECORD;
  }

  /*
   * Remove the key from a namespace.
   *
   * This removes the NVS entry. It does not overwrite the flash that held
   * it: the data stays there until NVS reuses the page.
   *
   * Returns true if no key is left in the namespace, which includes the case
   * where there was none.
   */
  MLKEM_ESP32_MUST_CHECK
  static bool eraseKeypair(const char *ns, NvsError *error = nullptr) {
    /* Opening for writing would create a permanent namespace just to
     * erase a key that never existed. */
    {
      nvs_detail::Namespace existing(ns, NVS_READONLY);
      if (existing.status == NvsError::NOT_FOUND) {
        return report(NvsError::OK, error);
      }
      if (existing.status != NvsError::OK) {
        return report(existing.status, error);
      }
    }
    nvs_detail::Namespace storage(ns, NVS_READWRITE);
    if (storage.status != NvsError::OK) {
      return report(storage.status, error);
    }
    esp_err_t err = nvs_erase_key(storage.handle, nvs_detail::RECORD_KEY);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
      return report(NvsError::OK, error);
    }
    size_t len = 0;
    bool erased = err == ESP_OK && nvs_commit(storage.handle) == ESP_OK &&
                  storage.recordLength(len) == NvsError::NOT_FOUND;
    return report(erased ? NvsError::OK : NvsError::ERASE_FAILED, error);
  }

 private:
  static bool report(NvsError result, NvsError *error) {
    if (error != nullptr) {
      *error = result;
    }
    return result == NvsError::OK;
  }

  /* What an error code of the library means here. */
  static NvsError fromLibrary(int ret) {
    switch (ret) {
      case 0: return NvsError::OK;
      case MLK_ERR_OUT_OF_MEMORY: return NvsError::OUT_OF_MEMORY;
      case MLK_ERR_RNG_FAIL: return NvsError::RANDOM_FAILED;
      case MLKEM_ESP32_ERR_INVALID_LENGTH: return NvsError::INVALID_LENGTH;
    }
    return NvsError::INVALID_KEY;
  }

  static size_t recordSize(size_t payloadLen) {
    return nvs_detail::HEADER_BYTES + payloadLen + nvs_detail::CRC_BYTES;
  }

  /* The first HEADER_BYTES bytes of a record of this parameter set. */
  static void writeHeader(uint8_t *r, uint8_t type, size_t payloadLen) {
    memcpy(r, nvs_detail::MAGIC, sizeof(nvs_detail::MAGIC));
    r[4] = nvs_detail::FORMAT_VERSION;
    r[5] = type;
    r[6] = static_cast<uint8_t>(L & 0xFF);
    r[7] = static_cast<uint8_t>(L >> 8);
    r[8] = static_cast<uint8_t>(payloadLen & 0xFF);
    r[9] = static_cast<uint8_t>(payloadLen >> 8);
  }

  /* generateAndSave() without the wiping. The randomness is used as
   * mlkem-native's keypair uses it (mlk_kem_keypair in kem.c): one request
   * of 64 bytes, which are the seed. */
  static NvsError generate(const char *ns, uint8_t *pk, uint8_t *sk) {
    nvs_detail::SecretBuffer seed(Key::SEED_SIZE);
    if (!seed.ok()) {
      return NvsError::OUT_OF_MEMORY;
    }
    if (mlkem_esp32_randombytes(seed.data(), Key::SEED_SIZE) != 0) {
      return NvsError::RANDOM_FAILED;
    }
    int ret = Key::generateKeypairFromSeed(pk, sk, seed.data(), Key::SEED_SIZE);
    if (ret != 0) {
      return fromLibrary(ret);
    }
    return store(ns, nvs_detail::TYPE_SEED, seed.data(), Key::SEED_SIZE);
  }

  /* The checks saveKeypair() makes before it stores anything. */
  static NvsError checkPair(const uint8_t *pk, size_t pklen, const uint8_t *sk,
                            size_t sklen) {
    if (pklen != Key::PUBLIC_KEY_SIZE || sklen != Key::SECRET_KEY_SIZE) {
      return NvsError::INVALID_LENGTH;
    }
    /* The carried key is no longer needed when encapsulation starts. */
    static_assert(Key::PUBLIC_KEY_SIZE >= Key::CIPHERTEXT_SIZE,
                  "ciphertext must fit in the public key buffer");
    nvs_detail::SecretBuffer work(Key::PUBLIC_KEY_SIZE +
                                  2 * Key::SHARED_SECRET_SIZE);
    if (!work.ok()) {
      return NvsError::OUT_OF_MEMORY;
    }
    uint8_t *carried = work.data();
    uint8_t *sent = carried + Key::PUBLIC_KEY_SIZE;
    uint8_t *received = sent + Key::SHARED_SECRET_SIZE;

    /* The secret key is well formed, and the public key it carries is the
     * one given. */
    int ret = Key::publicKeyFromSecretKey(carried, sk, sklen);
    if (ret != 0) {
      return fromLibrary(ret);
    }
    if (memcmp(carried, pk, Key::PUBLIC_KEY_SIZE) != 0) {
      return NvsError::INVALID_KEY;
    }
    /* The two work together. encapsulate() also makes the modulus check of
     * the public key. */
    uint8_t *ct = carried;
    ret = Key::encapsulate(ct, sent, pk, pklen);
    if (ret == 0) {
      ret = Key::decapsulate(received, ct, Key::CIPHERTEXT_SIZE, sk, sklen);
    }
    if (ret != 0) {
      return fromLibrary(ret);
    }
    uint8_t differ = 0;
    for (size_t i = 0; i < Key::SHARED_SECRET_SIZE; i++) {
      differ |= static_cast<uint8_t>(sent[i] ^ received[i]);
    }
    return differ == 0 ? NvsError::OK : NvsError::INVALID_KEY;
  }

  /* Write a record with this payload, after checking that it fits next to
   * the one it replaces, and read it back. */
  static NvsError store(const char *ns, uint8_t type, const uint8_t *payload,
                        size_t payloadLen) {
    size_t len = recordSize(payloadLen);
    nvs_detail::SecretBuffer record(len);
    if (!record.ok()) {
      return NvsError::OUT_OF_MEMORY;
    }
    uint8_t header[nvs_detail::HEADER_BYTES];
    uint8_t trailer[nvs_detail::CRC_BYTES];
    writeHeader(header, type, payloadLen);
    uint32_t crc = nvs_detail::crc32(
        payload, payloadLen, nvs_detail::crc32(header, sizeof(header)));
    trailer[0] = static_cast<uint8_t>(crc);
    trailer[1] = static_cast<uint8_t>(crc >> 8);
    trailer[2] = static_cast<uint8_t>(crc >> 16);
    trailer[3] = static_cast<uint8_t>(crc >> 24);

    uint8_t *r = record.data();
    memcpy(r, header, sizeof(header));
    memcpy(r + sizeof(header), payload, payloadLen);
    memcpy(r + sizeof(header) + payloadLen, trailer, sizeof(trailer));

    nvs_detail::Namespace storage(ns, NVS_READWRITE);
    if (storage.status != NvsError::OK) {
      return storage.status;
    }
    nvs_stats_t stats;
    if (nvs_get_stats(nullptr, &stats) != ESP_OK) {
      return NvsError::READ_FAILED;
    }
    if (stats.free_entries <
        nvs_detail::entriesFor(len) + nvs_detail::NVS_RESERVED_ENTRIES) {
      return NvsError::NO_SPACE;
    }
    if (nvs_set_blob(storage.handle, nvs_detail::RECORD_KEY, r, len) != ESP_OK ||
        nvs_commit(storage.handle) != ESP_OK) {
      return NvsError::WRITE_FAILED;
    }

    /* Read back into the same block and compare with the parts. */
    secureZero(r, len);
    size_t got = len;
    if (nvs_get_blob(storage.handle, nvs_detail::RECORD_KEY, r, &got) != ESP_OK ||
        got != len || memcmp(r, header, sizeof(header)) != 0 ||
        memcmp(r + sizeof(header), payload, payloadLen) != 0 ||
        memcmp(r + sizeof(header) + payloadLen, trailer, sizeof(trailer)) != 0) {
      return NvsError::WRITE_FAILED;
    }
    return NvsError::OK;
  }

  /* sk is null when only the public key was requested. */
  static NvsError load(const char *ns, uint8_t *pk, uint8_t *sk) {
    nvs_detail::Namespace storage(ns, NVS_READONLY);
    if (storage.status != NvsError::OK) {
      return storage.status;
    }
    size_t len = 0;
    NvsError result = storage.recordLength(len);
    if (result != NvsError::OK) {
      return result;
    }
    /* Reject impossible sizes before allocating, including truncated keys. */
    if (len != recordSize(MLKEM_ESP32_SEEDBYTES) &&
        len != recordSize(MLKEM512_SECRETKEYBYTES) &&
        len != recordSize(MLKEM768_SECRETKEYBYTES) &&
        len != recordSize(MLKEM1024_SECRETKEYBYTES)) {
      return NvsError::INVALID_RECORD;
    }
    nvs_detail::SecretBuffer record(len);
    if (!record.ok()) {
      return NvsError::OUT_OF_MEMORY;
    }
    size_t got = len;
    if (nvs_get_blob(storage.handle, nvs_detail::RECORD_KEY, record.data(),
                     &got) != ESP_OK || got != len) {
      return NvsError::READ_FAILED;
    }

    const uint8_t *r = record.data();
    const uint8_t *payload = r + nvs_detail::HEADER_BYTES;
    size_t payloadLen = len - nvs_detail::HEADER_BYTES - nvs_detail::CRC_BYTES;
    size_t parameterSet = nvs_detail::readLe16(r + 6);
    uint8_t type = r[5];
    if (memcmp(r, nvs_detail::MAGIC, sizeof(nvs_detail::MAGIC)) != 0 ||
        r[4] != nvs_detail::FORMAT_VERSION ||
        nvs_detail::readLe32(r + len - nvs_detail::CRC_BYTES) !=
            nvs_detail::crc32(r, len - nvs_detail::CRC_BYTES) ||
        nvs_detail::readLe16(r + 8) != payloadLen) {
      return NvsError::INVALID_RECORD;
    }
    /* A seed has the same size for every parameter set; a secret key has
     * the size of its own. */
    const size_t keyBytes = nvs_detail::secretKeyBytes(parameterSet);
    size_t expected = type == nvs_detail::TYPE_SEED
                          ? static_cast<size_t>(MLKEM_ESP32_SEEDBYTES)
                          : keyBytes;
    if ((type != nvs_detail::TYPE_SEED &&
         type != nvs_detail::TYPE_SECRET_KEY) ||
        keyBytes == 0 || payloadLen != expected) {
      return NvsError::INVALID_RECORD;
    }
    if (parameterSet != L) {
      return NvsError::WRONG_PARAMETER_SET;
    }

    if (type == nvs_detail::TYPE_SECRET_KEY) {
      int ret = Key::publicKeyFromSecretKey(pk, payload, payloadLen);
      if (ret == 0 && sk != nullptr) {
        memcpy(sk, payload, payloadLen);
      }
      return fromLibrary(ret);
    }
    if (sk != nullptr) {
      return fromLibrary(
          Key::generateKeypairFromSeed(pk, sk, payload, payloadLen));
    }
    /* Regenerating from a seed always produces both keys. */
    nvs_detail::SecretBuffer temporary(Key::SECRET_KEY_SIZE);
    if (!temporary.ok()) {
      return NvsError::OUT_OF_MEMORY;
    }
    return fromLibrary(Key::generateKeypairFromSeed(pk, temporary.data(),
                                                     payload, payloadLen));
  }
};

} /* namespace mlkem */

#endif /* MLKEM_NVS_H */
