/*
 * Key storage in NVS on the board. Driven by reboots.py over the serial
 * port (115200), or by hand from a serial monitor.
 *
 * Two records and two identities
 * ------------------------------
 * The firmware keeps two records of ML-KEM-1024, the largest parameter set,
 * one in each of the formats the NVS classes store:
 *
 *   seed   namespace "mlk_seed": the 64-byte seed       (saveSeed)
 *   key    namespace "mlk_key":  the secret key itself  (saveKeypair)
 *
 * and knows two identities, A and B: two key pairs that it computes at every
 * start from two fixed seeds. At every start it loads both records, says
 * what it found in each, and waits. It writes nothing until told to.
 *
 *   RECORD seed: A
 *   RECORD key: B
 *   READY
 *
 * What a record can be:
 *
 *   EMPTY      nothing is stored
 *   A, B       the public key AND the secret key loaded are, byte for byte,
 *              those of that identity, and a secret encapsulated to the
 *              public key is recovered with the secret key
 *   INVALID    anything else, with the reason
 *
 * The whole secret key is compared because nothing else sees all of it: its
 * last 32 bytes, z, are only used to answer invalid ciphertexts, so a key
 * with another z has the same public key, passes the checks of the library
 * and encapsulates and decapsulates.
 *
 * Commands, one per line
 * ----------------------
 *   status       report the two records again
 *   erase        erase both records
 *   save A       store identity A in both records (also: save B)
 *   alternate    store A, then B, then A... in both records, without end,
 *                printing a line per save: for resets at random moments
 *   functional   the functions of the NVS classes, in a namespace of their
 *                own: save, load, replace, another parameter set, erase,
 *                and a save refused because NVS is full
 *
 * Each command answers "DONE <command>" or "ERROR <command>: <reason>", and
 * then READY.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <Arduino.h>
#include <Preferences.h>
#include <bootloader_random.h>

#include <MLKEM1024.h>
#include <MLKEM1024_NVS.h>
#include <MLKEM512.h>
#include <MLKEM512_NVS.h>

typedef MLKEM1024 Kem;
typedef MLKEM1024_NVS Store;

static const char *const NS_SEED = "mlk_seed";
static const char *const NS_KEY = "mlk_key";
static const char *const NS_FUNCTIONAL = "mlk_func";
static const char *const NS_FILLER = "mlk_fill";

/* A key pair with the seed it comes from. */
struct Identity {
  char name;
  uint8_t seed[Kem::SEED_SIZE];
  uint8_t pk[Kem::PUBLIC_KEY_SIZE];
  uint8_t sk[Kem::SECRET_KEY_SIZE];
};

static Identity identityA, identityB;

/* What was loaded last. */
static uint8_t pk[Kem::PUBLIC_KEY_SIZE];
static uint8_t sk[Kem::SECRET_KEY_SIZE];
static uint8_t ct[Kem::CIPHERTEXT_SIZE];

/* The seeds of the host tests of the NVS classes: bytes i for A, 255 - i
 * for B. */
static bool makeIdentity(Identity &identity, char name) {
  identity.name = name;
  for (size_t i = 0; i < sizeof(identity.seed); i++) {
    identity.seed[i] =
        static_cast<uint8_t>(name == 'A' ? i : 255 - i);
  }
  return Kem::generateKeypairFromSeed(identity.pk, identity.sk, identity.seed,
                                      sizeof(identity.seed)) == 0;
}

static bool is(const Identity &identity) {
  return memcmp(pk, identity.pk, sizeof(pk)) == 0 &&
         memcmp(sk, identity.sk, sizeof(sk)) == 0;
}

/* Encapsulate to the public key loaded, decapsulate with the secret key
 * loaded. */
static bool pairWorks() {
  uint8_t ss1[Kem::SHARED_SECRET_SIZE];
  uint8_t ss2[Kem::SHARED_SECRET_SIZE];
  return Kem::encapsulate(ct, ss1, pk, sizeof(pk)) == 0 &&
         Kem::decapsulate(ss2, ct, sizeof(ct), sk, sizeof(sk)) == 0 &&
         memcmp(ss1, ss2, sizeof(ss1)) == 0;
}

/* Load the record of a namespace and say what it is. */
static void reportRecord(const char *label, const char *ns) {
  mlkem::NvsError error;
  Serial.printf("RECORD %s: ", label);
  if (!Store::loadKeypair(ns, pk, sk, &error)) {
    if (error == mlkem::NvsError::NOT_FOUND) {
      Serial.println("EMPTY");
    } else {
      Serial.printf("INVALID: does not load: %s\n", mlkem::nvsErrorText(error));
    }
    return;
  }
  const Identity *identity =
      is(identityA) ? &identityA : is(identityB) ? &identityB : NULL;
  if (identity == NULL) {
    bool pkA = memcmp(pk, identityA.pk, sizeof(pk)) == 0;
    bool pkB = memcmp(pk, identityB.pk, sizeof(pk)) == 0;
    Serial.printf("INVALID: loads, but is neither A nor B (public key: %s)\n",
                  pkA ? "that of A" : pkB ? "that of B" : "of neither");
  } else if (!pairWorks()) {
    Serial.printf("INVALID: is %c, but does not encapsulate and decapsulate\n",
                  identity->name);
  } else {
    Serial.printf("%c\n", identity->name);
  }
}

static void status() {
  reportRecord("seed", NS_SEED);
  reportRecord("key", NS_KEY);
}

/* Store an identity in both records. Returns NULL, or what failed. */
static const char *save(const Identity &identity, mlkem::NvsError *error) {
  if (!Store::saveSeed(NS_SEED, identity.seed, sizeof(identity.seed), error)) {
    return "seed record";
  }
  if (!Store::saveKeypair(NS_KEY, identity.pk, sizeof(identity.pk), identity.sk,
                          sizeof(identity.sk), error)) {
    return "key record";
  }
  return NULL;
}

/******************************* Functional ********************************/

static int functionalFailures;

static void check(bool ok, const char *what) {
  Serial.printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
  if (!ok) {
    functionalFailures++;
  }
}

static bool allZero(const uint8_t *data, size_t len) {
  uint8_t any = 0;
  for (size_t i = 0; i < len; i++) {
    any |= data[i];
  }
  return any == 0;
}

/* Free NVS entries a save of an ML-KEM-1024 secret key asks for: the 3182
 * bytes of the record in entries of 32, two chunk headers, the index of the
 * blob, and the page NVS keeps in reserve (src/MLKEM_NVS.h). */
static const size_t KEY_RECORD_NEEDS = (3182 + 31) / 32 + 2 + 1 + 126;

/* Fill NVS with other data until fewer than `target` entries are free.
 * Returns the free entries left, or 0 if it could not get there. */
static size_t fillUntilBelow(size_t target) {
  static uint8_t block[1024];
  Preferences filler;
  if (!filler.begin(NS_FILLER, false)) {
    return 0;
  }
  memset(block, 0x5A, sizeof(block));
  size_t free = filler.freeEntries();
  for (unsigned i = 0; i < 400 && free >= target; i++) {
    char key[8];
    snprintf(key, sizeof(key), "f%u", i);
    /* Large blocks while far from the target, small ones near it. */
    size_t size = free >= target + 40 ? sizeof(block) : 32;
    if (filler.putBytes(key, block, size) != size) {
      break;
    }
    free = filler.freeEntries();
  }
  filler.end();
  return free < target ? free : 0;
}

static void emptyFiller() {
  Preferences filler;
  if (filler.begin(NS_FILLER, false)) {
    filler.clear();
    filler.end();
  }
}

static void functional() {
  static uint8_t pk512[MLKEM512::PUBLIC_KEY_SIZE];
  static uint8_t sk512[MLKEM512::SECRET_KEY_SIZE];
  static uint8_t pk2[Kem::PUBLIC_KEY_SIZE];
  static uint8_t sk2[Kem::SECRET_KEY_SIZE];
  mlkem::NvsError error = mlkem::NvsError::OK;
  functionalFailures = 0;
  emptyFiller();

  /* Nothing stored. */
  check(Store::eraseKeypair(NS_FUNCTIONAL, &error),
        "erase: succeeds, whether there was a key or not");
  check(!Store::hasKeypair(NS_FUNCTIONAL), "empty: hasKeypair() says no");
  memset(pk, 0xAA, sizeof(pk));
  memset(sk, 0xAA, sizeof(sk));
  check(!Store::loadKeypair(NS_FUNCTIONAL, pk, sk, &error) &&
            error == mlkem::NvsError::NOT_FOUND &&
            allZero(pk, sizeof(pk)) && allZero(sk, sizeof(sk)),
        "empty: loadKeypair() fails with NOT_FOUND and leaves zeros");

  /* A different NVS type under the record name must not look absent. */
  {
    Preferences prefs;
    bool written = prefs.begin(NS_FUNCTIONAL, false) &&
                   prefs.putUChar("mlkem_key", 42) == 1;
    prefs.end();
    check(written && Store::hasKeypair(NS_FUNCTIONAL) &&
              !Store::loadKeypair(NS_FUNCTIONAL, pk, sk, &error) &&
              error == mlkem::NvsError::INVALID_RECORD &&
              allZero(pk, sizeof(pk)) && allZero(sk, sizeof(sk)),
          "wrong NVS type: INVALID_RECORD, outputs zero");
    check(Store::eraseKeypair(NS_FUNCTIONAL, &error),
          "erase: removes an invalid entry");
  }

  /* Generate and store, then load. */
  check(Store::generateAndSave(NS_FUNCTIONAL, pk2, sk2, &error),
        "generateAndSave(): succeeds");
  check(Store::hasKeypair(NS_FUNCTIONAL), "stored: hasKeypair() says yes");
  check(Store::loadKeypair(NS_FUNCTIONAL, pk, sk, &error) &&
            memcmp(pk, pk2, sizeof(pk)) == 0 &&
            memcmp(sk, sk2, sizeof(sk)) == 0,
        "loadKeypair(): the key pair generated, byte for byte");
  check(pairWorks(), "the key pair loaded encapsulates and decapsulates");
  memset(pk, 0xAA, sizeof(pk));
  check(Store::loadPublicKey(NS_FUNCTIONAL, pk, &error) &&
            memcmp(pk, pk2, sizeof(pk)) == 0,
        "loadPublicKey(): the same public key");

  /* Replace it, in both formats. */
  check(Store::saveSeed(NS_FUNCTIONAL, identityA.seed, sizeof(identityA.seed),
                        &error) &&
            Store::loadKeypair(NS_FUNCTIONAL, pk, sk, &error) && is(identityA),
        "saveSeed(): replaces the key pair, and A loads");
  check(Store::saveKeypair(NS_FUNCTIONAL, identityB.pk, sizeof(identityB.pk),
                           identityB.sk, sizeof(identityB.sk), &error) &&
            Store::loadKeypair(NS_FUNCTIONAL, pk, sk, &error) && is(identityB),
        "saveKeypair(): replaces the key pair, and B loads");

  memset(pk, 0xAA, sizeof(pk));
  check(Store::loadPublicKey(NS_FUNCTIONAL, pk, &error) &&
            memcmp(pk, identityB.pk, sizeof(pk)) == 0,
        "loadPublicKey(): extracts B from a secret-key record");

  /* What must be refused. */
  check(!Store::saveKeypair(NS_FUNCTIONAL, identityA.pk, sizeof(identityA.pk),
                            identityB.sk, sizeof(identityB.sk), &error) &&
            error == mlkem::NvsError::INVALID_KEY,
        "saveKeypair(): a public key of another pair is refused");
  check(!Store::saveSeed(NS_FUNCTIONAL, identityA.seed,
                         sizeof(identityA.seed) - 1, &error) &&
            error == mlkem::NvsError::INVALID_LENGTH,
        "saveSeed(): a seed of the wrong length is refused");
  memset(pk512, 0xAA, sizeof(pk512));
  memset(sk512, 0xAA, sizeof(sk512));
  check(!MLKEM512_NVS::loadKeypair(NS_FUNCTIONAL, pk512, sk512, &error) &&
            error == mlkem::NvsError::WRONG_PARAMETER_SET &&
            allZero(pk512, sizeof(pk512)) && allZero(sk512, sizeof(sk512)),
        "a record of ML-KEM-1024 does not load as ML-KEM-512");
  check(Store::loadKeypair(NS_FUNCTIONAL, pk, sk, &error) && is(identityB),
        "after the three refusals, B still loads");

  /* A save refused because NVS is full. */
  size_t freeBefore = 0;
  {
    Preferences prefs;
    if (prefs.begin(NS_FUNCTIONAL, true)) {
      freeBefore = prefs.freeEntries();
      prefs.end();
    }
  }
  size_t freeLeft = fillUntilBelow(KEY_RECORD_NEEDS);
  Serial.printf("NVS: %u entries free; filled until %u are, with %u needed to "
                "store a secret key\n",
                (unsigned)freeBefore, (unsigned)freeLeft,
                (unsigned)KEY_RECORD_NEEDS);
  check(freeLeft != 0, "NVS could be filled until a secret key does not fit");
  check(!Store::saveKeypair(NS_FUNCTIONAL, identityA.pk, sizeof(identityA.pk),
                            identityA.sk, sizeof(identityA.sk), &error) &&
            error == mlkem::NvsError::NO_SPACE,
        "full: saveKeypair() is refused with NO_SPACE");
  check(Store::loadKeypair(NS_FUNCTIONAL, pk, sk, &error) && is(identityB),
        "full: the key pair stored before, B, still loads");
  emptyFiller();
  check(Store::saveKeypair(NS_FUNCTIONAL, identityA.pk, sizeof(identityA.pk),
                           identityA.sk, sizeof(identityA.sk), &error) &&
            Store::loadKeypair(NS_FUNCTIONAL, pk, sk, &error) && is(identityA),
        "with room again: saveKeypair() succeeds, and A loads");

  /* Erase. */
  check(Store::eraseKeypair(NS_FUNCTIONAL, &error) &&
            !Store::hasKeypair(NS_FUNCTIONAL),
        "eraseKeypair(): nothing is left");
  check(!Store::loadKeypair(NS_FUNCTIONAL, pk, sk, &error) &&
            error == mlkem::NvsError::NOT_FOUND,
        "erased: loadKeypair() fails with NOT_FOUND");

  Kem::secureZero(sk2, sizeof(sk2));
  Serial.printf("Results: %s\n", functionalFailures == 0
                                     ? "ALL TESTS PASSED"
                                     : "SOME TESTS FAILED");
}

/******************************** Commands *********************************/

static void run(const char *command) {
  mlkem::NvsError error = mlkem::NvsError::OK;

  if (strcmp(command, "status") == 0) {
    status();
    Serial.println("DONE status");
  } else if (strcmp(command, "erase") == 0) {
    if (Store::eraseKeypair(NS_SEED, &error) &&
        Store::eraseKeypair(NS_KEY, &error)) {
      Serial.println("DONE erase");
    } else {
      Serial.printf("ERROR erase: %s\n", mlkem::nvsErrorText(error));
    }
  } else if (strcmp(command, "save A") == 0 || strcmp(command, "save B") == 0) {
    const Identity &identity = command[5] == 'A' ? identityA : identityB;
    const char *failed = save(identity, &error);
    if (failed == NULL) {
      Serial.printf("DONE %s\n", command);
    } else {
      Serial.printf("ERROR %s: %s: %s\n", command, failed,
                    mlkem::nvsErrorText(error));
    }
  } else if (strcmp(command, "alternate") == 0) {
    Serial.println("ALTERNATING");
    for (unsigned long n = 1;; n++) {
      const Identity &identity = n % 2 == 1 ? identityA : identityB;
      const char *failed = save(identity, &error);
      if (failed != NULL) {
        Serial.printf("ERROR alternate: save %lu, %c, %s: %s\n", n,
                      identity.name, failed, mlkem::nvsErrorText(error));
        break;
      }
      Serial.printf("SAVED %c %lu\n", identity.name, n);
      /* Let the idle task run. */
      delay(1);
    }
  } else if (strcmp(command, "functional") == 0) {
    functional();
    Serial.println("DONE functional");
  } else {
    Serial.printf("ERROR %s: unknown command\n", command);
  }
  Serial.println("READY");
}

void setup() {
  /* saveKeypair() and the check of each record loaded encapsulate, which
   * draws random numbers, and the radio is off: the hardware generator
   * needs this entropy source. */
  bootloader_random_enable();

  Serial.begin(115200);
  delay(500);
  Serial.println();
  Serial.println("NVS-DEVICE START");
  if (!makeIdentity(identityA, 'A') || !makeIdentity(identityB, 'B')) {
    Serial.println("ERROR start: the identities could not be computed");
  }
  status();
  /* No command is sent before the first READY, so whatever has arrived by
   * now is noise: a board with a USB-UART bridge can see a stray byte on
   * its receive line when it is reset. */
  while (Serial.available() > 0) {
    Serial.read();
  }
  Serial.println("READY");
}

void loop() {
  static char line[32];
  static size_t used = 0;
  while (Serial.available() > 0) {
    char c = static_cast<char>(Serial.read());
    if (c == '\r') {
      continue;
    }
    if (c != '\n') {
      /* A command is printable ASCII: anything else is noise on the line. */
      if (c >= 0x20 && c < 0x7f && used < sizeof(line) - 1) {
        line[used++] = c;
      }
      continue;
    }
    line[used] = '\0';
    used = 0;
    if (line[0] != '\0') {
      run(line);
    }
  }
  delay(10);
}
