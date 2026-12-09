/*
 * mlkem_native_all.h - mlkem-native's C API for ML-KEM-512, 768 and 1024
 *
 * mlkem_native.h declares one parameter set per inclusion: the one named by
 * MLK_CONFIG_PARAMETER_SET, ML-KEM-768 by default. This header includes it
 * once for each parameter set, as mlkem-native's own
 * examples/multilevel_build/mlkem_native_all.h does, so that all of these
 * are declared:
 *
 *   PQCP_MLKEM_NATIVE_MLKEM512_keypair, PQCP_MLKEM_NATIVE_MLKEM768_keypair,
 *   PQCP_MLKEM_NATIVE_MLKEM1024_keypair, and so on for the rest of the API,
 *
 * together with the sizes (MLKEM768_PUBLICKEYBYTES, ...) and the error codes
 * (MLK_ERR_INVALID_PK, ...).
 *
 * These are mlkem-native's functions under mlkem-native's rules, which are
 * in mlkem_native.h: every buffer has the size its parameter type says, and
 * nobody checks it. The functions of mlkem_esp32.h and the MLKEM512,
 * MLKEM768 and MLKEM1024 classes take the length of every input and check
 * it; most programs should use those.
 *
 * Include it instead of mlkem_native.h, not after it: the parameter set that
 * mlkem_native.h declared would be declared a second time, which is valid
 * but draws a warning from compilers asked for -Wredundant-decls.
 *
 * Differences from upstream's file: it includes "mlkem_native.h" from this
 * directory, and it leaves MLK_CONFIG_PARAMETER_SET as the includer had it.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef MLKEM_NATIVE_ALL_H
#define MLKEM_NATIVE_ALL_H

/* The value the includer had, if any, is restored at the end. */
#pragma push_macro("MLK_CONFIG_PARAMETER_SET")

/* API for ML-KEM-512 */
#undef MLK_CONFIG_PARAMETER_SET
#undef MLK_H
#define MLK_CONFIG_PARAMETER_SET 512
#include "mlkem_native.h"

/* API for ML-KEM-768 */
#undef MLK_CONFIG_PARAMETER_SET
#undef MLK_H
#define MLK_CONFIG_PARAMETER_SET 768
#include "mlkem_native.h"

/* API for ML-KEM-1024 */
#undef MLK_CONFIG_PARAMETER_SET
#undef MLK_H
#define MLK_CONFIG_PARAMETER_SET 1024
#include "mlkem_native.h"

#undef MLK_CONFIG_PARAMETER_SET
#pragma pop_macro("MLK_CONFIG_PARAMETER_SET")

#endif /* MLKEM_NATIVE_ALL_H */
