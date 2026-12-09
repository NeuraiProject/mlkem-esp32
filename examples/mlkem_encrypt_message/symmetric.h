/*
 * symmetric.h - HKDF-SHA256 and AES-256-GCM with the Mbed TLS that comes
 * with the ESP32 core
 *
 * Mbed TLS changed the way it offers its functions, and each version of the
 * Arduino core for the ESP32 brings a different one:
 *
 *   core 2.0.x   Mbed TLS 2   mbedtls/md.h and mbedtls/gcm.h
 *   core 3.x     Mbed TLS 3   those, and the PSA Crypto API
 *   core 4.x     Mbed TLS 4   the PSA Crypto API only
 *
 * The three functions below hide that difference from the sketch, so that it
 * can be read as what it is about. symmetric.cpp uses mbedtls/md.h and
 * mbedtls/gcm.h where they exist, and the PSA Crypto API on core 4.x.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef MLKEM_EXAMPLE_SYMMETRIC_H
#define MLKEM_EXAMPLE_SYMMETRIC_H

#include <stddef.h>
#include <stdint.h>

namespace symmetric {

const size_t KEY_SIZE = 32;   /* AES-256 */
const size_t NONCE_SIZE = 12; /* the nonce size AES-GCM is designed for */
const size_t TAG_SIZE = 16;

/*
 * HKDF-SHA256 (RFC 5869) with an empty salt, for up to 32 bytes of output:
 * derives from `secret` the `outLen` bytes of key material that `label`
 * names. What two different labels give is unrelated.
 */
bool derive(const uint8_t *secret, size_t secretLen, const char *label,
            uint8_t *out, size_t outLen);

/*
 * Encrypt `len` bytes of `message` under `key` (KEY_SIZE bytes) and `nonce`
 * (NONCE_SIZE bytes). Writes len + TAG_SIZE bytes to `sealed`: the encrypted
 * message followed by its tag.
 *
 * A nonce must never be used for two messages under the same key.
 */
bool seal(const uint8_t *key, const uint8_t *nonce, const uint8_t *message,
          size_t len, uint8_t *sealed);

/*
 * The reverse: `sealed` holds len + TAG_SIZE bytes. Writes `len` bytes to
 * `message` and returns true only if the tag verifies, that is, if `sealed`
 * is what seal() wrote under this key and nonce. Otherwise it returns false
 * and leaves `message` at zero.
 */
bool open(const uint8_t *key, const uint8_t *nonce, const uint8_t *sealed,
          size_t len, uint8_t *message);

}  // namespace symmetric

#endif /* MLKEM_EXAMPLE_SYMMETRIC_H */
