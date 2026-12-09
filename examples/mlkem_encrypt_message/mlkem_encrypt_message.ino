/*
 * Sending an encrypted message with ML-KEM-768
 *
 * ML-KEM does not encrypt messages: it gives two sides the same 32-byte
 * secret. This sketch shows what is done with it.
 *
 *   receiver                                sender
 *   --------                                ------
 *   generates a key pair
 *   public key  ------------------------->  checks the public key
 *                                           encapsulates: shared secret and
 *                                             KEM ciphertext
 *                                           derives an AES key from the
 *                                             shared secret (HKDF-SHA256)
 *                                           encrypts the message
 *                                             (AES-256-GCM)
 *               <-------------------------  packet: KEM ciphertext,
 *                                             encrypted message, tag
 *   decapsulates: the same shared secret
 *   derives the same AES key
 *   decrypts and checks the tag
 *
 * Both sides are in this sketch, and what travels between them is a buffer
 * with its length, as it would arrive from a network. Each side treats what
 * it receives as untrusted: it passes the length it got, and the library
 * rejects a wrong one.
 *
 * What to keep in mind when using this in a real design:
 *
 * - The shared secret is not used as a key directly: keys are derived from
 *   it with HKDF, with a label that says what each one is for.
 * - One encapsulation, one message. The key and the nonce derived here must
 *   encrypt a single message. To send more under the same shared secret,
 *   give each message a different nonce, such as a counter, and never use
 *   one twice.
 * - A KEM ciphertext that was altered does not make decapsulate() fail: it
 *   gives another shared secret, so another key, and it is the tag of
 *   AES-GCM that does not verify. Checking that tag is not optional.
 * - ML-KEM does not say who is on the other side. The sender must know that
 *   the public key is the receiver's, and the receiver learns nothing about
 *   who sent the message. Public keys are authenticated with a signature,
 *   for example ML-DSA.
 *
 * AES-GCM and HMAC come from mbedTLS, which is part of the ESP32 core.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <Arduino.h>
#include <bootloader_random.h>
#include <mbedtls/gcm.h>
#include <mbedtls/md.h>

#include <MLKEM768.h>

static const size_t AEAD_KEY_SIZE = 32;   /* AES-256 */
static const size_t AEAD_NONCE_SIZE = 12; /* AES-GCM */
static const size_t AEAD_TAG_SIZE = 16;   /* AES-GCM */

/* A packet is the KEM ciphertext, the encrypted message and the tag. */
static const size_t MAX_MESSAGE_BYTES = 128;
static const size_t PACKET_OVERHEAD = MLKEM768::CIPHERTEXT_SIZE + AEAD_TAG_SIZE;

/* The receiver's key pair. */
static uint8_t receiverPk[MLKEM768::PUBLIC_KEY_SIZE];
static uint8_t receiverSk[MLKEM768::SECRET_KEY_SIZE];

/* What travels from the sender to the receiver. */
static uint8_t packet[PACKET_OVERHEAD + MAX_MESSAGE_BYTES];

/*
 * HKDF-SHA256 (RFC 5869) with an empty salt, for up to 32 bytes of output:
 * derives from the shared secret the key material that `label` names.
 *
 * Written with HMAC because not every ESP32 core has the HKDF of mbedTLS
 * compiled in.
 */
static bool deriveBytes(const uint8_t *secret, size_t secretLen,
                        const char *label, uint8_t *out, size_t outLen) {
  const mbedtls_md_info_t *sha256 = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  const uint8_t salt[32] = {0};
  const uint8_t one = 0x01;
  uint8_t prk[32];
  uint8_t block[32];
  mbedtls_md_context_t hmac;

  if (sha256 == NULL || outLen > sizeof(block)) {
    return false;
  }
  mbedtls_md_init(&hmac);
  bool ok =
      // Extract: PRK = HMAC(salt, secret)
      mbedtls_md_hmac(sha256, salt, sizeof(salt), secret, secretLen, prk) == 0 &&
      // Expand, first block: T(1) = HMAC(PRK, label || 0x01)
      mbedtls_md_setup(&hmac, sha256, 1) == 0 &&
      mbedtls_md_hmac_starts(&hmac, prk, sizeof(prk)) == 0 &&
      mbedtls_md_hmac_update(&hmac, (const uint8_t *)label, strlen(label)) == 0 &&
      mbedtls_md_hmac_update(&hmac, &one, 1) == 0 &&
      mbedtls_md_hmac_finish(&hmac, block) == 0;
  mbedtls_md_free(&hmac);
  if (ok) {
    memcpy(out, block, outLen);
  }
  MLKEM768::secureZero(prk, sizeof(prk));
  MLKEM768::secureZero(block, sizeof(block));
  return ok;
}

/* The AES key and the nonce for the one message of a shared secret. */
static bool deriveKeyAndNonce(const uint8_t *sharedSecret, uint8_t *key,
                              uint8_t *nonce) {
  return deriveBytes(sharedSecret, MLKEM768::SHARED_SECRET_SIZE,
                     "mlkem-esp32 example: AES-256-GCM key", key, AEAD_KEY_SIZE) &&
         deriveBytes(sharedSecret, MLKEM768::SHARED_SECRET_SIZE,
                     "mlkem-esp32 example: AES-256-GCM nonce", nonce,
                     AEAD_NONCE_SIZE);
}

/*
 * The sender. Encrypts message for the owner of publicKey, which it
 * received from outside: a pointer and the length that came with it.
 *
 * Writes the packet to out, which has room for PACKET_OVERHEAD + messageLen
 * bytes, and returns its length; 0 on failure.
 */
static size_t encryptFor(const uint8_t *publicKey, size_t publicKeyLen,
                         const uint8_t *message, size_t messageLen,
                         uint8_t *out) {
  uint8_t sharedSecret[MLKEM768::SHARED_SECRET_SIZE];
  uint8_t key[AEAD_KEY_SIZE];
  uint8_t nonce[AEAD_NONCE_SIZE];
  uint8_t *kemCiphertext = out;
  uint8_t *encrypted = out + MLKEM768::CIPHERTEXT_SIZE;
  uint8_t *tag = encrypted + messageLen;
  size_t packetLen = 0;

  // The length is the one received: a key of another size, or one that is
  // not a valid ML-KEM-768 key, is rejected here.
  int ret = MLKEM768::encapsulate(kemCiphertext, sharedSecret, publicKey,
                                  publicKeyLen);
  if (ret != 0) {
    Serial.printf("  sender: the public key was rejected (code %d)\n", ret);
    return 0;
  }

  mbedtls_gcm_context gcm;
  mbedtls_gcm_init(&gcm);
  if (deriveKeyAndNonce(sharedSecret, key, nonce) &&
      mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, AEAD_KEY_SIZE * 8) == 0 &&
      mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT, messageLen, nonce,
                                AEAD_NONCE_SIZE, NULL, 0, message, encrypted,
                                AEAD_TAG_SIZE, tag) == 0) {
    packetLen = PACKET_OVERHEAD + messageLen;
  } else {
    Serial.println("  sender: could not encrypt");
  }
  mbedtls_gcm_free(&gcm);

  MLKEM768::secureZero(sharedSecret, sizeof(sharedSecret));
  MLKEM768::secureZero(key, sizeof(key));
  MLKEM768::secureZero(nonce, sizeof(nonce));
  return packetLen;
}

/*
 * The receiver. Decrypts a packet received from outside with its secret
 * key. Writes the message to out, which has room for MAX_MESSAGE_BYTES, and
 * its length to outLen. Returns false if the packet is not one that the
 * owner of the public key was sent, untouched.
 */
static bool decryptPacket(const uint8_t *received, size_t receivedLen,
                          const uint8_t *secretKey, size_t secretKeyLen,
                          uint8_t *out, size_t *outLen) {
  uint8_t sharedSecret[MLKEM768::SHARED_SECRET_SIZE];
  uint8_t key[AEAD_KEY_SIZE];
  uint8_t nonce[AEAD_NONCE_SIZE];
  bool ok = false;

  // Lengths first: the packet comes from outside.
  if (receivedLen < PACKET_OVERHEAD ||
      receivedLen - PACKET_OVERHEAD > MAX_MESSAGE_BYTES) {
    Serial.println("  receiver: the packet does not have a valid length");
    return false;
  }
  size_t messageLen = receivedLen - PACKET_OVERHEAD;
  const uint8_t *kemCiphertext = received;
  const uint8_t *encrypted = received + MLKEM768::CIPHERTEXT_SIZE;
  const uint8_t *tag = encrypted + messageLen;

  // This returns 0 for every ciphertext of the right length. If it was
  // altered, the shared secret is simply not the sender's.
  int ret = MLKEM768::decapsulate(sharedSecret, kemCiphertext,
                                  MLKEM768::CIPHERTEXT_SIZE, secretKey,
                                  secretKeyLen);
  if (ret != 0) {
    Serial.printf("  receiver: decapsulation failed (code %d)\n", ret);
    return false;
  }

  mbedtls_gcm_context gcm;
  mbedtls_gcm_init(&gcm);
  if (deriveKeyAndNonce(sharedSecret, key, nonce) &&
      mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, AEAD_KEY_SIZE * 8) == 0) {
    // Decrypts and checks the tag. With a wrong key or an altered packet
    // the tag does not verify.
    if (mbedtls_gcm_auth_decrypt(&gcm, messageLen, nonce, AEAD_NONCE_SIZE, NULL, 0,
                                 tag, AEAD_TAG_SIZE, encrypted, out) == 0) {
      *outLen = messageLen;
      ok = true;
    } else {
      // Do not use what a failed decryption left in the buffer.
      MLKEM768::secureZero(out, MAX_MESSAGE_BYTES);
      Serial.println("  receiver: the tag does not verify, packet rejected");
    }
  } else {
    Serial.println("  receiver: could not set up the decryption");
  }
  mbedtls_gcm_free(&gcm);

  MLKEM768::secureZero(sharedSecret, sizeof(sharedSecret));
  MLKEM768::secureZero(key, sizeof(key));
  MLKEM768::secureZero(nonce, sizeof(nonce));
  return ok;
}

void setup() {
  // Key generation and encapsulation draw random numbers. With Wi-Fi and
  // Bluetooth off, the hardware generator of the ESP32 needs this entropy
  // source to be on: see the mlkem_random_source example. A sketch that
  // uses Wi-Fi does not need it, and must not call it.
  bootloader_random_enable();

  Serial.begin(115200);
  delay(1000);
  Serial.println();
  Serial.println("=== Encrypting a message with ML-KEM-768 and AES-256-GCM ===");

  const char *message = "Hello from the post-quantum side!";
  size_t messageLen = strlen(message);
  uint8_t decrypted[MAX_MESSAGE_BYTES];
  size_t decryptedLen = 0;

  // The receiver generates its key pair and publishes the public key.
  if (MLKEM768::generateKeypair(receiverPk, receiverSk) != 0) {
    Serial.println("ERROR: key generation failed");
    bootloader_random_disable();
    return;
  }

  // 1. A message goes through
  Serial.println("\n1. Sender encrypts, receiver decrypts");
  size_t packetLen = encryptFor(receiverPk, sizeof(receiverPk),
                                (const uint8_t *)message, messageLen, packet);

  // 2. A public key of the wrong length
  Serial.println("\n2. Sender is given a public key that is one byte short");
  static uint8_t unused[PACKET_OVERHEAD + MAX_MESSAGE_BYTES];
  size_t refused = encryptFor(receiverPk, sizeof(receiverPk) - 1,
                              (const uint8_t *)message, messageLen, unused);

  // The last random numbers have been drawn.
  bootloader_random_disable();

  Serial.printf("\nPacket for step 1: %u bytes for a message of %u\n",
                (unsigned)packetLen, (unsigned)messageLen);
  if (packetLen != 0 && decryptPacket(packet, packetLen, receiverSk,
                                      sizeof(receiverSk), decrypted,
                                      &decryptedLen)) {
    Serial.printf("  receiver: \"%.*s\"\n", (int)decryptedLen,
                  (const char *)decrypted);
  }
  bool delivered = packetLen != 0 && decryptedLen == messageLen &&
                   memcmp(decrypted, message, messageLen) == 0;

  // 3. A packet altered on the way
  Serial.println("\n3. One bit of the KEM ciphertext is changed on the way");
  packet[10] ^= 0x01;
  bool acceptedAltered = decryptPacket(packet, packetLen, receiverSk,
                                       sizeof(receiverSk), decrypted,
                                       &decryptedLen);
  packet[10] ^= 0x01;

  // 4. A packet cut short
  Serial.println("\n4. The packet arrives cut short");
  bool acceptedShort = decryptPacket(packet, PACKET_OVERHEAD - 1, receiverSk,
                                     sizeof(receiverSk), decrypted,
                                     &decryptedLen);

  MLKEM768::secureZero(receiverSk, sizeof(receiverSk));
  MLKEM768::secureZero(decrypted, sizeof(decrypted));

  Serial.println();
  if (delivered && refused == 0 && !acceptedAltered && !acceptedShort) {
    Serial.println("=== Done: the message arrived, and the three wrong "
                   "inputs were rejected ===");
  } else {
    Serial.println("=== FAILED: something did not behave as described ===");
  }
}

void loop() {
  delay(1000);
}
