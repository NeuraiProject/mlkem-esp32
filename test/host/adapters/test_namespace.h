/*
 * test_namespace.h - names of the API under test, for mlkem-native's tests
 *
 * Stands in for mlkem-native's test/src/test_namespace.h when its tests are
 * built against this library. Upstream's file forms the function names as
 * <prefix>_<name>, which fits a build of a single parameter set. This
 * library is a multi-level build, in which the parameter set is appended to
 * the prefix (PQCP_MLKEM_NATIVE_MLKEM768_keypair), so here the names are
 * formed as <prefix><parameter set>_<name>. Everything else is as upstream.
 *
 * test/host/run.sh copies this file next to the tests, which include it by
 * name from their own directory.
 *
 * Adapted from mlkem-native (Apache-2.0 OR ISC OR MIT).
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef TEST_NAMESPACE_H
#define TEST_NAMESPACE_H

/* Build-config-independent aliases for the public API under test. */
#define MLK_TEST_CONCAT_(a, b) a##b
#define MLK_TEST_CONCAT(a, b) MLK_TEST_CONCAT_(a, b)
#define MLKEM_NAMESPACE(sym)                                         \
  MLK_TEST_CONCAT(                                                   \
      MLK_TEST_CONCAT(MLK_TEST_CONCAT(MLK_CONFIG_NAMESPACE_PREFIX,   \
                                      MLK_CONFIG_PARAMETER_SET),     \
                      _),                                            \
      sym)

#define mlk_kem_keypair MLKEM_NAMESPACE(keypair)
#define mlk_kem_keypair_derand MLKEM_NAMESPACE(keypair_derand)
#define mlk_kem_enc MLKEM_NAMESPACE(enc)
#define mlk_kem_enc_derand MLKEM_NAMESPACE(enc_derand)
#define mlk_kem_check_pk MLKEM_NAMESPACE(check_pk)
#define mlk_kem_dec MLKEM_NAMESPACE(dec)
#define mlk_kem_check_sk MLKEM_NAMESPACE(check_sk)

/* The sizes of the parameter set the test is built for. */
#define MLKEM_PK_BYTES MLKEM_PUBLICKEYBYTES(MLK_CONFIG_PARAMETER_SET)
#define MLKEM_SK_BYTES MLKEM_SECRETKEYBYTES(MLK_CONFIG_PARAMETER_SET)
#define MLKEM_CT_BYTES MLKEM_CIPHERTEXTBYTES(MLK_CONFIG_PARAMETER_SET)

#endif /* !TEST_NAMESPACE_H */
