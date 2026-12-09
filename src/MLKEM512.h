/*
 * MLKEM512.h - Arduino-friendly C++ wrapper for ML-KEM-512
 *
 * ML-KEM-512: NIST security category 1 (~AES-128)
 *   Public key:       800 bytes
 *   Secret key:     1,632 bytes
 *   Ciphertext:       768 bytes
 *   Shared secret:     32 bytes
 *
 * The operations are documented in MLKEM.h:
 *
 *   MLKEM512::generateKeypair(pk, sk)
 *   MLKEM512::generateKeypairFromSeed(pk, sk, seed, seedlen)
 *   MLKEM512::encapsulate(ct, ss, pk, pklen)
 *   MLKEM512::decapsulate(ss, ct, ctlen, sk, sklen)
 *   MLKEM512::checkPublicKey(pk, pklen)
 *   MLKEM512::checkSecretKey(sk, sklen)
 *   MLKEM512::publicKeyFromSecretKey(pk, sk, sklen)
 *   MLKEM512::secureZero(ptr, len)
 *
 * and the sizes PUBLIC_KEY_SIZE, SECRET_KEY_SIZE, CIPHERTEXT_SIZE,
 * SHARED_SECRET_SIZE, SEED_SIZE.
 *
 * Copyright (c) Asimov / NeuraiProject
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef MLKEM512_WRAPPER_H
#define MLKEM512_WRAPPER_H

#include "MLKEM.h"

class MLKEM512 : public mlkem::Variant<512> {};

#endif /* MLKEM512_WRAPPER_H */
