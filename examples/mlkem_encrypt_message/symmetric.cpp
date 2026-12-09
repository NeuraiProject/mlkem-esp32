/*
 * symmetric.cpp - HKDF-SHA256 and AES-256-GCM with the Mbed TLS that comes
 * with the ESP32 core
 *
 * See symmetric.h. Each of the two halves below gives HMAC-SHA256 and
 * AES-256-GCM with one form of Mbed TLS. HKDF, at the end, is written once
 * with that HMAC: not every ESP32 core has the HKDF of Mbed TLS compiled in.
 *
 * mbedtls/gcm.h is a public header up to Mbed TLS 3. Mbed TLS 4 has it too,
 * but in mbedtls/private/, and what it offers to programs is the PSA Crypto
 * API.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "symmetric.h"

#include <string.h>

#include <MLKEM768.h> /* for secureZero() */

namespace symmetric {
namespace {

const size_t HASH_SIZE = 32; /* SHA-256 */

}  // namespace
}  // namespace symmetric

#if __has_include(<mbedtls/gcm.h>)

/* --- Mbed TLS 2 and 3 (core 2.0.x and 3.x) --- */

#include <mbedtls/gcm.h>
#include <mbedtls/md.h>

namespace symmetric {
namespace {

/* HMAC-SHA256, under `key`, of the bytes of `a` followed by those of `b`. */
bool hmacSha256(const uint8_t *key, size_t keyLen, const uint8_t *a,
                size_t aLen, const uint8_t *b, size_t bLen, uint8_t *mac) {
  const mbedtls_md_info_t *sha256 =
      mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  mbedtls_md_context_t hmac;
  if (sha256 == NULL) {
    return false;
  }
  mbedtls_md_init(&hmac);
  bool ok = mbedtls_md_setup(&hmac, sha256, 1) == 0 &&
            mbedtls_md_hmac_starts(&hmac, key, keyLen) == 0 &&
            mbedtls_md_hmac_update(&hmac, a, aLen) == 0 &&
            mbedtls_md_hmac_update(&hmac, b, bLen) == 0 &&
            mbedtls_md_hmac_finish(&hmac, mac) == 0;
  mbedtls_md_free(&hmac);
  return ok;
}

}  // namespace

bool seal(const uint8_t *key, const uint8_t *nonce, const uint8_t *message,
          size_t len, uint8_t *sealed) {
  mbedtls_gcm_context gcm;
  mbedtls_gcm_init(&gcm);
  bool ok =
      mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, KEY_SIZE * 8) == 0 &&
      mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT, len, nonce,
                                NONCE_SIZE, NULL, 0, message, sealed, TAG_SIZE,
                                sealed + len) == 0;
  mbedtls_gcm_free(&gcm);
  return ok;
}

bool open(const uint8_t *key, const uint8_t *nonce, const uint8_t *sealed,
          size_t len, uint8_t *message) {
  mbedtls_gcm_context gcm;
  mbedtls_gcm_init(&gcm);
  /* MBEDTLS_ERR_GCM_AUTH_FAILED if the tag does not verify. */
  bool ok =
      mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, KEY_SIZE * 8) == 0 &&
      mbedtls_gcm_auth_decrypt(&gcm, len, nonce, NONCE_SIZE, NULL, 0,
                               sealed + len, TAG_SIZE, sealed, message) == 0;
  mbedtls_gcm_free(&gcm);
  if (!ok) {
    memset(message, 0, len);
  }
  return ok;
}

}  // namespace symmetric

#else

/* --- Mbed TLS 4 (core 4.x): the PSA Crypto API --- */

#include <psa/crypto.h>

namespace symmetric {
namespace {

/*
 * Hand a key to PSA for one use. PSA keeps its own copy, which
 * psa_destroy_key() erases.
 */
bool importKey(psa_key_type_t type, psa_algorithm_t algorithm,
               psa_key_usage_t usage, const uint8_t *key, size_t keyLen,
               psa_key_id_t *id) {
  psa_key_attributes_t attributes = psa_key_attributes_init();
  psa_set_key_type(&attributes, type);
  psa_set_key_algorithm(&attributes, algorithm);
  psa_set_key_usage_flags(&attributes, usage);
  /* psa_crypto_init() does nothing if the program has already called it. */
  return psa_crypto_init() == PSA_SUCCESS &&
         psa_import_key(&attributes, key, keyLen, id) == PSA_SUCCESS;
}

/* HMAC-SHA256, under `key`, of the bytes of `a` followed by those of `b`. */
bool hmacSha256(const uint8_t *key, size_t keyLen, const uint8_t *a,
                size_t aLen, const uint8_t *b, size_t bLen, uint8_t *mac) {
  const psa_algorithm_t algorithm = PSA_ALG_HMAC(PSA_ALG_SHA_256);
  psa_mac_operation_t operation = psa_mac_operation_init();
  psa_key_id_t id;
  size_t written = 0;
  if (!importKey(PSA_KEY_TYPE_HMAC, algorithm, PSA_KEY_USAGE_SIGN_MESSAGE, key,
                 keyLen, &id)) {
    return false;
  }
  bool ok = psa_mac_sign_setup(&operation, id, algorithm) == PSA_SUCCESS &&
            psa_mac_update(&operation, a, aLen) == PSA_SUCCESS &&
            psa_mac_update(&operation, b, bLen) == PSA_SUCCESS &&
            psa_mac_sign_finish(&operation, mac, HASH_SIZE, &written) ==
                PSA_SUCCESS &&
            written == HASH_SIZE;
  psa_mac_abort(&operation);
  psa_destroy_key(id);
  return ok;
}

}  // namespace

bool seal(const uint8_t *key, const uint8_t *nonce, const uint8_t *message,
          size_t len, uint8_t *sealed) {
  psa_key_id_t id;
  size_t written = 0;
  if (!importKey(PSA_KEY_TYPE_AES, PSA_ALG_GCM, PSA_KEY_USAGE_ENCRYPT, key,
                 KEY_SIZE, &id)) {
    return false;
  }
  psa_status_t status =
      psa_aead_encrypt(id, PSA_ALG_GCM, nonce, NONCE_SIZE, NULL, 0, message,
                       len, sealed, len + TAG_SIZE, &written);
  psa_destroy_key(id);
  return status == PSA_SUCCESS && written == len + TAG_SIZE;
}

bool open(const uint8_t *key, const uint8_t *nonce, const uint8_t *sealed,
          size_t len, uint8_t *message) {
  psa_key_id_t id;
  size_t written = 0;
  memset(message, 0, len);
  if (!importKey(PSA_KEY_TYPE_AES, PSA_ALG_GCM, PSA_KEY_USAGE_DECRYPT, key,
                 KEY_SIZE, &id)) {
    return false;
  }
  /* PSA_ERROR_INVALID_SIGNATURE if the tag does not verify. */
  psa_status_t status =
      psa_aead_decrypt(id, PSA_ALG_GCM, nonce, NONCE_SIZE, NULL, 0, sealed,
                       len + TAG_SIZE, message, len, &written);
  psa_destroy_key(id);
  if (status != PSA_SUCCESS || written != len) {
    memset(message, 0, len);
    return false;
  }
  return true;
}

}  // namespace symmetric

#endif

/* --- HKDF-SHA256, with the HMAC of either form --- */

namespace symmetric {

bool derive(const uint8_t *secret, size_t secretLen, const char *label,
            uint8_t *out, size_t outLen) {
  const uint8_t salt[HASH_SIZE] = {0};
  const uint8_t one = 0x01;
  uint8_t prk[HASH_SIZE];
  uint8_t block[HASH_SIZE];

  if (outLen > HASH_SIZE) {
    return false;
  }
  bool ok =
      // Extract: PRK = HMAC(salt, secret)
      hmacSha256(salt, sizeof(salt), secret, secretLen, NULL, 0, prk) &&
      // Expand, first block: T(1) = HMAC(PRK, label || 0x01)
      hmacSha256(prk, sizeof(prk), (const uint8_t *)label, strlen(label), &one,
                 1, block);
  if (ok) {
    memcpy(out, block, outLen);
  }
  MLKEM768::secureZero(prk, sizeof(prk));
  MLKEM768::secureZero(block, sizeof(block));
  return ok;
}

}  // namespace symmetric
