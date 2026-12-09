/*
 * The library behind a line protocol, for test/host/interop.py, which
 * compares it with an independent implementation of ML-KEM.
 *
 * One request per line on standard input, one answer per line on standard
 * output. Byte strings are hex; "-" stands for an empty one.
 *
 *   keygen <level>                    ok <pk> <sk>
 *   keygen-seed <level> <seed>        ok <pk> <sk>
 *   encaps <level> <pk>               ok <ct> <ss>
 *   encaps-with <level> <pk> <m>      ok <ct> <ss>   m is the randomness
 *   decaps <level> <sk> <ct>          ok <ss>
 *   check-pk <level> <pk>             ok
 *   check-sk <level> <sk>             ok
 *   pk-from-sk <level> <sk>           ok <pk>
 *
 * An operation that fails answers "error <code>", with the code the library
 * returned; a request that is not understood ends the program.
 *
 * Everything goes through the C++ classes. encaps-with registers a random
 * source for the one call, which hands out m.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "port_api.h"

static bool unhex(const std::string &hex, Buf *out) {
  if (hex == "-") {
    *out = Buf();
    return true;
  }
  if (hex.size() % 2 != 0) {
    return false;
  }
  Buf bytes(hex.size() / 2);
  for (size_t i = 0; i < bytes.size(); i++) {
    unsigned value = 0;
    for (size_t j = 0; j < 2; j++) {
      const char c = hex[2 * i + j];
      unsigned digit;
      if (c >= '0' && c <= '9') {
        digit = static_cast<unsigned>(c - '0');
      } else if (c >= 'a' && c <= 'f') {
        digit = static_cast<unsigned>(c - 'a') + 10;
      } else if (c >= 'A' && c <= 'F') {
        digit = static_cast<unsigned>(c - 'A') + 10;
      } else {
        return false;
      }
      value = value * 16 + digit;
    }
    bytes[i] = static_cast<uint8_t>(value);
  }
  *out = bytes;
  return true;
}

static std::string hex(const Buf &bytes) {
  static const char digits[] = "0123456789abcdef";
  if (bytes.size() == 0) {
    return "-";
  }
  std::string out;
  for (size_t i = 0; i < bytes.size(); i++) {
    out += digits[bytes.data()[i] >> 4];
    out += digits[bytes.data()[i] & 15];
  }
  return out;
}

/* Hands out the given bytes to one request of their size. */
struct Given {
  const Buf *bytes;
  bool used;
};

static int givenSource(uint8_t *out, size_t outlen, void *context) {
  Given *given = static_cast<Given *>(context);
  if (given->used || given->bytes->size() != outlen) {
    return -1;
  }
  std::memcpy(out, given->bytes->data(), outlen);
  given->used = true;
  return 0;
}

static const Api *apiOf(const std::string &level) {
  const Api *classes = allApis() + LEVELS;
  if (level == "512") {
    return &classes[0];
  }
  if (level == "768") {
    return &classes[1];
  }
  if (level == "1024") {
    return &classes[2];
  }
  return nullptr;
}

static void answer(const Call &call, int outputs) {
  if (call.ret != 0) {
    std::cout << "error " << call.ret << std::endl;
    return;
  }
  std::cout << "ok";
  if (outputs >= 1) {
    std::cout << " " << hex(call.out1);
  }
  if (outputs >= 2) {
    std::cout << " " << hex(call.out2);
  }
  std::cout << std::endl;
}

int main() {
  std::string line;
  while (std::getline(std::cin, line)) {
    std::istringstream words(line);
    std::string op, level, word;
    words >> op >> level;
    std::vector<Buf> args;
    bool understood = true;
    while (words >> word) {
      Buf bytes;
      understood = unhex(word, &bytes) && understood;
      args.push_back(bytes);
    }
    const Api *api = apiOf(level);
    if (api == nullptr || !understood) {
      std::fprintf(stderr, "interop_tool: bad request: %s\n", line.c_str());
      return 2;
    }

    if (op == "keygen" && args.size() == 0) {
      answer(invoke(*api, KEYPAIR), 2);
    } else if (op == "keygen-seed" && args.size() == 1) {
      answer(invoke(*api, KEYPAIR_FROM_SEED, args[0]), 2);
    } else if (op == "encaps" && args.size() == 1) {
      answer(invoke(*api, ENCAPSULATE, args[0]), 2);
    } else if (op == "encaps-with" && args.size() == 2) {
      Given given = {&args[1], false};
      mlkem::setRandomSource(givenSource, &given);
      answer(invoke(*api, ENCAPSULATE, args[0]), 2);
      mlkem::setRandomSource(nullptr);
    } else if (op == "decaps" && args.size() == 2) {
      answer(invoke(*api, DECAPSULATE, args[1], args[0]), 1);
    } else if (op == "check-pk" && args.size() == 1) {
      answer(invoke(*api, CHECK_PUBLIC_KEY, args[0]), 0);
    } else if (op == "check-sk" && args.size() == 1) {
      answer(invoke(*api, CHECK_SECRET_KEY, args[0]), 0);
    } else if (op == "pk-from-sk" && args.size() == 1) {
      answer(invoke(*api, PUBLIC_KEY_FROM_SECRET_KEY, args[0]), 1);
    } else {
      std::fprintf(stderr, "interop_tool: bad request: %s\n", line.c_str());
      return 2;
    }
  }
  return 0;
}
