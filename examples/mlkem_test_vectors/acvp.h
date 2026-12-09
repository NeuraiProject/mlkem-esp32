/*
 * acvp.h - NIST ACVP test cases for ML-KEM, through the public API
 *
 * Runs the cases of acvp_vectors.h, which scripts/gen_acvp_vectors.py takes
 * from the files of the NIST ACVP server. The header that comes with this
 * sketch has a part of them, small enough to keep in flash: from every
 * group of the NIST files, one case of each outcome.
 *
 *   key generation    seed -> public key, secret key
 *   encapsulation     public key, randomness -> ciphertext, shared secret
 *   decapsulation     secret key (or its seed), ciphertext -> shared secret,
 *                     for a ciphertext that is accepted and for one that is
 *                     rejected, which gives the secret of implicit rejection
 *   key checks        a valid and an invalid key of each kind
 *
 * While it runs, the library takes its randomness from a test source
 * (test_random.h), which hands each encapsulation the randomness of its
 * case. The default source is registered again before run() returns.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef ACVP_H
#define ACVP_H

namespace acvp {

struct Totals {
  unsigned cases;       /* cases in acvp_vectors.h */
  unsigned passed;
  unsigned failed;
  unsigned omitted;     /* cases of a group the generator did not understand:
                           not run, and not passed */
  unsigned sourceCases; /* cases the NIST files have */
};

/*
 * Called after every case. failure is NULL if the case passed; otherwise it
 * says what went wrong. file and group name the case in the NIST files,
 * together with its tcId.
 */
typedef void (*Report)(const char *file, const char *group, unsigned tcId,
                       const char *failure, void *context);

/* Run every case. report may be NULL. */
Totals run(Report report, void *context);

/* Where the cases come from. */
const char *title();

} /* namespace acvp */

#endif /* ACVP_H */
