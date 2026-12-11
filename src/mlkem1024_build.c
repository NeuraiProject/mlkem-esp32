/*
 * mlkem1024_build.c - ML-KEM-1024 level-specific compilation unit
 *
 * This file compiles the ML-KEM-1024 level-dependent code as a single
 * translation unit, next to the default level-768 build of the individual
 * source files and to mlkem512_build.c. It is one of the "no shared" builds
 * of mlkem-native's examples/multilevel_build.
 *
 * Mechanism:
 *   - mlkem_native_config.h configures a multi-level build. The namespace
 *     prefix is PQCP_MLKEM_NATIVE_MLKEM: level-dependent symbols get the
 *     parameter set appended (PQCP_MLKEM_NATIVE_MLKEM1024_keypair) and
 *     shared symbols do not.
 *   - MLK_CONFIG_PARAMETER_SET=1024 selects the ML-KEM-1024 parameter set
 *     (k=4; public key 1568, secret key 3168, ciphertext 1568 bytes).
 *   - MLK_CONFIG_MULTILEVEL_NO_SHARED leaves the shared code (polynomial
 *     arithmetic, sampling, FIPS 202) out of this unit. It is emitted once,
 *     by the default level-768 compilation of the individual source files,
 *     which builds with MLK_CONFIG_MULTILEVEL_WITH_SHARED.
 *
 * The files included below are the level-dependent ones: those that
 * upstream does not guard with MLK_CONFIG_MULTILEVEL_NO_SHARED.
 * scripts/update_mlkem_native.sh warns if that set changes.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define MLK_CONFIG_PARAMETER_SET 1024
#define MLK_CONFIG_MULTILEVEL_NO_SHARED

#include "mlkem-native/indcpa.c"
#include "mlkem-native/kem.c"
#include "mlkem-native/poly_k.c"
