/*
 * In-memory stand-in for the ESP-IDF NVS calls used by MLKEM_NVS.h.
 * Each write or erase happens immediately. Faults can interrupt an operation,
 * damage the stored bytes or fail a later commit or read. The board tests
 * cover the internal behaviour of NVS during a reset.
 *
 * mocknvs::state() holds the storage, a model of how many NVS entries the
 * stored data takes, and the faults a test can ask for.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef MOCK_NVS_H
#define MOCK_NVS_H

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace mocknvs {

typedef std::vector<uint8_t> Blob;
typedef std::map<std::string, Blob> Namespace;

/* What the nvs_set_blob() call chosen with putFaultOnCall does instead of
 * writing and saying so. */
enum PutFault {
  PUT_OK,
  PUT_REFUSED,           /* writes nothing and reports failure */
  PUT_DONE_BUT_REPORTED, /* writes, and reports failure */
  PUT_DROPPED,           /* writes nothing, and reports success */
  PUT_CORRUPTED,         /* writes with one bit flipped; reports success */
  PUT_TRUNCATED          /* writes all but the last byte; reports success */
};

struct State {
  std::map<std::string, Namespace> data;

  /* Size model: the default "nvs" partition of the Arduino core has 20 KB,
   * which is 630 entries, and NVS keeps one page of 126 for itself.
   * otherEntries stands for the data of other users of the partition. */
  size_t totalEntries;
  size_t otherEntries;

  bool failBegin;     /* nvs_open() fails */
  bool failStats;
  bool failLength;
  bool failRead;
  bool failCommit;
  bool wrongType;
  bool failFind;
  bool failRemove;    /* nvs_erase_key() fails and leaves the entry in place */
  PutFault putFault;  /* what the faulty nvs_set_blob() call does */
  int putFaultOnCall; /* which call that is (1 = the next); 0 = none */

  int putCalls;        /* nvs_set_blob() calls that reached the storage */
  int removeCalls;     /* nvs_erase_key() calls that reached the storage */
  int operations;      /* writes and removals carried out */
  int cutAfter;        /* once this many are carried out, power is lost:
                          nothing is written or removed any more; -1 = never */
  int refusedForSpace; /* writes refused because they did not fit */

  State() { reset(); }

  void reset() {
    data.clear();
    totalEntries = 630;
    otherEntries = 0;
    clearFaults();
  }

  void clearFaults() {
    failBegin = false;
    failStats = failLength = failRead = failCommit = wrongType = failFind = false;
    failRemove = false;
    putFault = PUT_OK;
    putFaultOnCall = 0;
    putCalls = 0;
    removeCalls = 0;
    operations = 0;
    cutAfter = -1;
    refusedForSpace = 0;
  }

  /* Entries a blob takes when it is written in one piece: its data in
   * 32-byte entries, the header of its chunk and its index. */
  static size_t entriesFor(size_t len) { return (len + 31) / 32 + 2; }

  size_t usedEntries() const {
    size_t used = otherEntries;
    for (std::map<std::string, Namespace>::const_iterator ns = data.begin();
         ns != data.end(); ++ns) {
      used += 1; /* the namespace itself */
      for (Namespace::const_iterator kv = ns->second.begin();
           kv != ns->second.end(); ++kv) {
        used += entriesFor(kv->second.size());
      }
    }
    return used;
  }

  size_t freeEntries() const {
    size_t used = usedEntries();
    return used >= totalEntries ? 0 : totalEntries - used;
  }

  bool powerLost() const { return cutAfter >= 0 && operations >= cutAfter; }
};

inline State &state() {
  static State s;
  return s;
}

/* NVS takes names of 1 to 15 characters, for namespaces and for keys. */
inline bool validName(const char *name) {
  return name != NULL && name[0] != '\0' && strlen(name) <= 15;
}

} /* namespace mocknvs */

typedef int esp_err_t;
enum {
  ESP_OK, ESP_FAIL, ESP_ERR_NVS_NOT_FOUND, ESP_ERR_NVS_TYPE_MISMATCH,
  ESP_ERR_NVS_INVALID_LENGTH
};
enum nvs_open_mode_t { NVS_READONLY, NVS_READWRITE };
struct nvs_stats_t {
  size_t free_entries;
};
struct nvs_handle_t {
  mocknvs::Namespace *entries;
  nvs_open_mode_t mode;
};

inline esp_err_t nvs_open(const char *name, nvs_open_mode_t mode,
                          nvs_handle_t *handle) {
  mocknvs::State &s = mocknvs::state();
  if (s.failBegin || !mocknvs::validName(name)) return ESP_FAIL;
  if (mode == NVS_READONLY && !s.data.count(name)) return ESP_ERR_NVS_NOT_FOUND;
  handle->entries = &s.data[name];
  handle->mode = mode;
  return ESP_OK;
}

inline void nvs_close(nvs_handle_t) {}

inline esp_err_t nvs_commit(nvs_handle_t handle) {
  return handle.mode == NVS_READWRITE && !mocknvs::state().failCommit
             ? ESP_OK : ESP_FAIL;
}

inline esp_err_t nvs_get_stats(const char *, nvs_stats_t *stats) {
  if (mocknvs::state().failStats) return ESP_FAIL;
  stats->free_entries = mocknvs::state().freeEntries();
  return ESP_OK;
}

enum nvs_type_t { NVS_TYPE_U8, NVS_TYPE_BLOB };

inline esp_err_t nvs_find_key(nvs_handle_t handle, const char *key,
                              nvs_type_t *type) {
  mocknvs::State &s = mocknvs::state();
  if (s.failFind) return ESP_FAIL;
  if (!handle.entries->count(key)) return ESP_ERR_NVS_NOT_FOUND;
  *type = s.wrongType ? NVS_TYPE_U8 : NVS_TYPE_BLOB;
  return ESP_OK;
}

inline esp_err_t nvs_get_blob(nvs_handle_t handle, const char *key,
                              void *buf, size_t *len) {
  mocknvs::State &s = mocknvs::state();
  if (buf ? s.failRead : s.failLength) return ESP_FAIL;
  auto it = handle.entries->find(key);
  if (it == handle.entries->end()) return ESP_ERR_NVS_NOT_FOUND;
  if (s.wrongType) return ESP_ERR_NVS_NOT_FOUND;  // Arduino core 3.3.8
  const mocknvs::Blob &blob = it->second;
  if (buf) {
    if (*len < blob.size()) return ESP_ERR_NVS_INVALID_LENGTH;
    if (!blob.empty()) memcpy(buf, blob.data(), blob.size());
  }
  *len = blob.size();
  return ESP_OK;
}

inline esp_err_t nvs_set_blob(nvs_handle_t handle, const char *key,
                              const void *value, size_t len) {
  mocknvs::State &s = mocknvs::state();
  if (handle.mode != NVS_READWRITE || !mocknvs::validName(key) ||
      !value || !len) return ESP_FAIL;
  s.putCalls++;
  if (s.powerLost()) return ESP_FAIL;
  mocknvs::PutFault fault =
      s.putCalls == s.putFaultOnCall ? s.putFault : mocknvs::PUT_OK;
  if (fault == mocknvs::PUT_REFUSED) return ESP_FAIL;
  if (fault == mocknvs::PUT_DROPPED) return ESP_OK;
  if (s.freeEntries() < mocknvs::State::entriesFor(len) + 126) {
    s.refusedForSpace++;
    return ESP_FAIL;
  }
  const uint8_t *bytes = static_cast<const uint8_t *>(value);
  mocknvs::Blob &stored = (*handle.entries)[key];
  stored.assign(bytes, bytes + len);
  if (fault == mocknvs::PUT_CORRUPTED) stored[len / 2] ^= 0x10;
  if (fault == mocknvs::PUT_TRUNCATED) stored.pop_back();
  s.operations++;
  return fault == mocknvs::PUT_DONE_BUT_REPORTED ? ESP_FAIL : ESP_OK;
}

inline esp_err_t nvs_erase_key(nvs_handle_t handle, const char *key) {
  mocknvs::State &s = mocknvs::state();
  if (handle.mode != NVS_READWRITE) return ESP_FAIL;
  s.removeCalls++;
  if (!handle.entries->count(key)) return ESP_ERR_NVS_NOT_FOUND;
  if (s.failRemove || s.powerLost()) return ESP_FAIL;
  handle.entries->erase(key);
  s.operations++;
  return ESP_OK;
}

#endif /* MOCK_NVS_H */
