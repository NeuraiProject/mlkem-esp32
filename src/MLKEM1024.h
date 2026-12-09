/*
 * MLKEM1024.h - Arduino-friendly C++ wrapper for ML-KEM-1024
 *
 * ML-KEM-1024: NIST security category 5 (~AES-256)
 *   Public key:     1,568 bytes
 *   Secret key:     3,168 bytes
 *   Ciphertext:     1,568 bytes
 *   Shared secret:     32 bytes
 *
 * The operations are documented in MLKEM.h:
 *
 *   MLKEM1024::generateKeypair(pk, sk)
 *   MLKEM1024::generateKeypairFromSeed(pk, sk, seed, seedlen)
 *   MLKEM1024::encapsulate(ct, ss, pk, pklen)
 *   MLKEM1024::decapsulate(ss, ct, ctlen, sk, sklen)
 *   MLKEM1024::checkPublicKey(pk, pklen)
 *   MLKEM1024::checkSecretKey(sk, sklen)
 *   MLKEM1024::publicKeyFromSecretKey(pk, sk, sklen)
 *   MLKEM1024::secureZero(ptr, len)
 *
 * and the sizes PUBLIC_KEY_SIZE, SECRET_KEY_SIZE, CIPHERTEXT_SIZE,
 * SHARED_SECRET_SIZE, SEED_SIZE.
 *
 * Copyright (c) Asimov / NeuraiProject
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef MLKEM1024_WRAPPER_H
#define MLKEM1024_WRAPPER_H

#include "MLKEM.h"

class MLKEM1024 : public mlkem::Variant<1024> {};

#endif /* MLKEM1024_WRAPPER_H */
