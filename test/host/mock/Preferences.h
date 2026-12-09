/*
 * In-memory stand-in for the Preferences library of the ESP32 Arduino core,
 * for the host tests of the NVS classes.
 *
 * The methods the NVS classes use return what the real ones return
 * (libraries/Preferences/src/Preferences.cpp, read in Arduino-ESP32 2.0.17
 * and 3.3.9, which agree), including the odd cases: a namespace that does
 * not exist cannot be opened read-only, names are limited to 15 characters,
 * and getBytes() returns 0 when the buffer is too small.
 *
 * What it does not imitate is the inside of NVS. A putBytes() or a remove()
 * here either happens or does not, which is what NVS promises for one entry
 * (it writes the new value, then erases the old one). Whether a real ESP32
 * keeps that promise when it is reset in the middle is tested on the board,
 * not here.
 *
 * mocknvs::state() holds the storage, a model of how many NVS entries the
 * stored data takes, and the faults a test can ask for.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef MOCK_PREFERENCES_H
#define MOCK_PREFERENCES_H

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace mocknvs {

typedef std::vector<uint8_t> Blob;
typedef std::map<std::string, Blob> Namespace;

/* What the putBytes() call chosen with putFaultOnCall does instead of
 * writing and saying so. */
enum PutFault {
  PUT_OK,
  PUT_REFUSED,           /* writes nothing and returns 0 */
  PUT_DONE_BUT_REPORTED, /* writes, and returns 0 all the same */
  PUT_DROPPED,           /* writes nothing, and returns the length */
  PUT_CORRUPTED,         /* writes with one bit flipped; returns the length */
  PUT_TRUNCATED          /* writes all but the last byte; returns the length */
};

struct State {
  std::map<std::string, Namespace> data;

  /* Size model: the default "nvs" partition of the Arduino core has 20 KB,
   * which is 630 entries, and NVS keeps one page of 126 for itself.
   * otherEntries stands for the data of other users of the partition. */
  size_t totalEntries;
  size_t otherEntries;

  bool failBegin;     /* begin() fails */
  bool failRemove;    /* remove() fails and leaves the entry in place */
  PutFault putFault;  /* what the faulty putBytes() call does */
  int putFaultOnCall; /* which call that is (1 = the next); 0 = none */

  int putCalls;        /* putBytes() calls that reached the storage */
  int removeCalls;     /* remove() calls that reached the storage */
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

class Preferences {
 public:
  Preferences() : started_(false), readOnly_(false) {}
  ~Preferences() { end(); }

  bool begin(const char *name, bool readOnly = false,
             const char *partition_label = NULL) {
    mocknvs::State &s = mocknvs::state();
    (void)partition_label;
    if (started_ || s.failBegin || !mocknvs::validName(name)) return false;
    /* nvs_open() gives ESP_ERR_NVS_NOT_FOUND for a namespace that does not
     * exist yet, unless it is opened for writing, which creates it. */
    if (readOnly && s.data.find(name) == s.data.end()) return false;
    if (!readOnly) s.data[name];
    name_ = name;
    readOnly_ = readOnly;
    started_ = true;
    return true;
  }

  void end() { started_ = false; }

  size_t putBytes(const char *key, const void *value, size_t len) {
    mocknvs::State &s = mocknvs::state();
    if (!started_ || !key || !value || !len || readOnly_) return 0;
    if (!mocknvs::validName(key)) return 0;
    s.putCalls++;
    if (s.powerLost()) return 0;
    mocknvs::PutFault fault =
        s.putFaultOnCall != 0 && s.putCalls == s.putFaultOnCall ? s.putFault
                                                                : mocknvs::PUT_OK;
    if (fault == mocknvs::PUT_REFUSED) return 0;
    if (fault == mocknvs::PUT_DROPPED) return len;
    /* NVS writes the new value while the old one is still there, and keeps
     * a page of 126 entries free. */
    if (s.freeEntries() < mocknvs::State::entriesFor(len) + 126) {
      s.refusedForSpace++;
      return 0;
    }
    const uint8_t *bytes = static_cast<const uint8_t *>(value);
    mocknvs::Blob &stored = s.data[name_][key];
    stored.assign(bytes, bytes + len);
    if (fault == mocknvs::PUT_CORRUPTED) stored[len / 2] ^= 0x10;
    if (fault == mocknvs::PUT_TRUNCATED) stored.pop_back();
    s.operations++;
    return fault == mocknvs::PUT_DONE_BUT_REPORTED ? 0 : len;
  }

  bool isKey(const char *key) {
    return started_ && mocknvs::validName(key) && find(key) != NULL;
  }

  size_t getBytesLength(const char *key) {
    if (!started_ || !key) return 0;
    const mocknvs::Blob *v = find(key);
    return v ? v->size() : 0;
  }

  size_t getBytes(const char *key, void *buf, size_t maxLen) {
    size_t len = getBytesLength(key);
    if (!len || !buf || !maxLen) return len;
    if (len > maxLen) return 0;
    memcpy(buf, find(key)->data(), len);
    return len;
  }

  bool remove(const char *key) {
    mocknvs::State &s = mocknvs::state();
    if (!started_ || !key || readOnly_) return false;
    s.removeCalls++;
    if (s.failRemove || s.powerLost()) return false;
    if (s.data[name_].erase(key) != 1) return false;
    s.operations++;
    return true;
  }

  /* nvs_get_stats() of the default partition: it needs no open namespace. */
  size_t freeEntries() { return mocknvs::state().freeEntries(); }

 private:
  const mocknvs::Blob *find(const char *key) {
    mocknvs::State &s = mocknvs::state();
    std::map<std::string, mocknvs::Namespace>::iterator ns = s.data.find(name_);
    if (ns == s.data.end()) return NULL;
    mocknvs::Namespace::iterator it = ns->second.find(key);
    return it == ns->second.end() ? NULL : &it->second;
  }

  bool started_;
  bool readOnly_;
  std::string name_;
};

#endif /* MOCK_PREFERENCES_H */
