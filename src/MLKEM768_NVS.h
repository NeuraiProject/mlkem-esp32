/*
 * MLKEM768_NVS.h - persistent storage of an ML-KEM-768 key pair in NVS
 *
 * Keys survive reboots and power cycles. The operations are documented in
 * MLKEM_NVS.h:
 *
 *   MLKEM768_NVS::generateAndSave(ns, pk, sk)
 *   MLKEM768_NVS::saveSeed(ns, seed, seedlen)
 *   MLKEM768_NVS::saveKeypair(ns, pk, pklen, sk, sklen)
 *   MLKEM768_NVS::loadKeypair(ns, pk, sk)
 *   MLKEM768_NVS::loadPublicKey(ns, pk)
 *   MLKEM768_NVS::hasKeypair(ns)
 *   MLKEM768_NVS::eraseKeypair(ns)
 *
 * Each but hasKeypair() takes an optional last argument, mlkem::NvsError *,
 * that receives the reason for a failure.
 *
 * What is written to NVS: 78 bytes for a key pair stored as its seed,
 * 2,414 bytes for one stored as its secret key.
 *
 * Requires: ESP32 Arduino core with the Preferences library (included by
 * default)
 *
 * Copyright (c) Asimov / NeuraiProject
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef MLKEM768_NVS_H
#define MLKEM768_NVS_H

#include "MLKEM768.h"
#include "MLKEM_NVS.h"

class MLKEM768_NVS : public mlkem::Nvs<768> {};

#endif /* MLKEM768_NVS_H */
