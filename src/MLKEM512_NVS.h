/*
 * MLKEM512_NVS.h - persistent storage of an ML-KEM-512 key pair in NVS
 *
 * Keys survive reboots and power cycles. The operations are documented in
 * MLKEM_NVS.h:
 *
 *   MLKEM512_NVS::generateAndSave(ns, pk, sk)
 *   MLKEM512_NVS::saveSeed(ns, seed, seedlen)
 *   MLKEM512_NVS::saveKeypair(ns, pk, pklen, sk, sklen)
 *   MLKEM512_NVS::loadKeypair(ns, pk, sk)
 *   MLKEM512_NVS::loadPublicKey(ns, pk)
 *   MLKEM512_NVS::hasKeypair(ns)
 *   MLKEM512_NVS::eraseKeypair(ns)
 *
 * Each but hasKeypair() takes an optional last argument, mlkem::NvsError *,
 * that receives the reason for a failure.
 *
 * What is written to NVS: 78 bytes for a key pair stored as its seed,
 * 1,646 bytes for one stored as its secret key.
 *
 * Requires: ESP32 Arduino core with the Preferences library (included by
 * default)
 *
 * Copyright (c) Asimov / NeuraiProject
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef MLKEM512_NVS_H
#define MLKEM512_NVS_H

#include "MLKEM512.h"
#include "MLKEM_NVS.h"

class MLKEM512_NVS : public mlkem::Nvs<512> {};

#endif /* MLKEM512_NVS_H */
