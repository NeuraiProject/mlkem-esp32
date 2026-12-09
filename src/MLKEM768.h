/*
 * MLKEM768.h - Arduino-friendly C++ wrapper for ML-KEM-768
 *
 * ML-KEM-768: NIST security category 3 (~AES-192)
 *   Public key:     1,184 bytes
 *   Secret key:     2,400 bytes
 *   Ciphertext:     1,088 bytes
 *   Shared secret:     32 bytes
 *
 * The operations are documented in MLKEM.h:
 *
 *   MLKEM768::generateKeypair(pk, sk)
 *   MLKEM768::generateKeypairFromSeed(pk, sk, seed, seedlen)
 *   MLKEM768::encapsulate(ct, ss, pk, pklen)
 *   MLKEM768::decapsulate(ss, ct, ctlen, sk, sklen)
 *   MLKEM768::checkPublicKey(pk, pklen)
 *   MLKEM768::checkSecretKey(sk, sklen)
 *   MLKEM768::publicKeyFromSecretKey(pk, sk, sklen)
 *   MLKEM768::secureZero(ptr, len)
 *
 * and the sizes PUBLIC_KEY_SIZE, SECRET_KEY_SIZE, CIPHERTEXT_SIZE,
 * SHARED_SECRET_SIZE, SEED_SIZE.
 *
 * Copyright (c) Asimov / NeuraiProject
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef MLKEM768_WRAPPER_H
#define MLKEM768_WRAPPER_H

#include "MLKEM.h"

class MLKEM768 : public mlkem::Variant<768> {};

#endif /* MLKEM768_WRAPPER_H */
