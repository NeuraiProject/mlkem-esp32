/*
 * MLKEM1024_NVS.h - persistent storage of an ML-KEM-1024 key pair in NVS
 *
 * Keys survive reboots and power cycles. The operations are documented in
 * MLKEM_NVS.h:
 *
 *   MLKEM1024_NVS::generateAndSave(ns, pk, sk)
 *   MLKEM1024_NVS::saveSeed(ns, seed, seedlen)
 *   MLKEM1024_NVS::saveKeypair(ns, pk, pklen, sk, sklen)
 *   MLKEM1024_NVS::loadKeypair(ns, pk, sk)
 *   MLKEM1024_NVS::loadPublicKey(ns, pk)
 *   MLKEM1024_NVS::hasKeypair(ns)
 *   MLKEM1024_NVS::eraseKeypair(ns)
 *
 * Each but hasKeypair() takes an optional last argument, mlkem::NvsError *,
 * that receives the reason for a failure.
 *
 * What is written to NVS: 78 bytes for a key pair stored as its seed,
 * 3,182 bytes for one stored as its secret key.
 *
 * Requires: ESP32 Arduino core with the Preferences library (included by
 * default)
 *
 * Copyright (c) Asimov / NeuraiProject
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef MLKEM1024_NVS_H
#define MLKEM1024_NVS_H

#include "MLKEM1024.h"
#include "MLKEM_NVS.h"

class MLKEM1024_NVS : public mlkem::Nvs<1024> {};

#endif /* MLKEM1024_NVS_H */
