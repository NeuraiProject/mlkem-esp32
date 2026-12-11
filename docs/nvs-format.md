# NVS key record format

`MLKEM512_NVS`, `MLKEM768_NVS` and `MLKEM1024_NVS` store one ML-KEM key pair
per NVS namespace, as a single blob under the key `mlkem_key`. They write
and read it through the ESP-IDF NVS API in `src/MLKEM_NVS.h`.

## Record

All multi-byte fields are little-endian.

| Offset | Size | Field | Value |
| --- | --- | --- | --- |
| 0 | 4 | Magic | `M` `L` `K` `K` |
| 4 | 1 | Format version | `1` |
| 5 | 1 | Content | `1` = seed, `2` = secret key |
| 6 | 2 | Parameter set | `512`, `768` or `1024` |
| 8 | 2 | Payload length | `n` |
| 10 | `n` | Payload | see below |
| 10 + `n` | 4 | CRC-32 | IEEE 802.3, over bytes 0 to 9 + `n` |

| Content | Payload | Record size | NVS entries |
| --- | --- | --- | --- |
| Seed, any parameter set | The 64-byte seed | 78 bytes | 6 |
| Secret key, ML-KEM-512 | The 1,632-byte secret key | 1,646 bytes | 55 |
| Secret key, ML-KEM-768 | The 2,400-byte secret key | 2,414 bytes | 79 |
| Secret key, ML-KEM-1024 | The 3,168-byte secret key | 3,182 bytes | 103 |

The seed is the values `d` and `z` of FIPS 203, Algorithm 16, one after the
other: the input of `generateKeypairFromSeed()`, and the "coins" of
mlkem-native's `keypair_derand`. The secret key is the decapsulation key of
FIPS 203, as `generateKeypair()` gives it.

`generateAndSave()` and `saveSeed()` write a seed record. `saveKeypair()`
writes a secret-key record, because a key pair that already exists has no
seed to store.

The public key is not stored. Loading gives it back: from a seed by
generating the key pair again, from a secret key by copying out the public
key that every ML-KEM secret key carries. A stored public key that could
disagree with the stored secret key does not exist.

The NVS entries of the table are what a save counts for its record: 32 bytes
of data in each, two chunk headers and one index. NVS writes a record of
these sizes as one chunk, or as two when the page in use has no room for all
of it, so the count is the most the record can take.

## Why one record

NVS writes a new value before it erases the old one, and replaces one entry
at a time. With the whole key pair in one entry, a save that is interrupted
or fails cannot leave half of one key pair and half of another, as it could
with two entries.

It is meant to leave the previous key pair or the new one. With the NVS of
ESP-IDF v5.5 and v6.1 (Arduino cores 3.3.12 and 4.0.0) it can also leave
none, in two ways: see "What NVS does not give you".

## Saving

1. Lengths first: a seed, a public key or a secret key of the wrong length
   is refused with `INVALID_LENGTH` and nothing else is done.
2. `saveKeypair()` checks the pair, with the checks of FIPS 203, section
   7.1, that can be made without the seed: the secret key passes the hash
   check of section 7.3 and carries exactly the public key given, and a
   secret encapsulated to the public key is recovered with the secret key.
   The encapsulation also makes the modulus check of section 7.2. A pair
   that fails is refused with `INVALID_KEY`.
3. The free NVS entries are compared with the entries of the record plus
   the page that NVS keeps for itself, 126 entries, which NVS counts among
   the free ones: 132 for a seed and 181, 205 and 229 for a secret key of
   ML-KEM-512, ML-KEM-768 and ML-KEM-1024. With fewer, nothing is written,
   the save fails with `NO_SPACE` and the previous key pair stays in place.
   Replacing a record needs this room as well, because the old record is
   erased only after the new one is written. The count is an estimate that
   keeps away from writes that cannot fit. A failed free-space query returns
   `READ_FAILED` before writing the record.
4. The record is written with one call, and read back and compared. A
   difference, or a refusal of NVS, is `WRITE_FAILED`. By then NVS has
   erased the previous record, so after `WRITE_FAILED` the namespace may
   hold none.

`generateAndSave()` asks the random source for the 64 bytes of the seed in
one request, as key generation does, generates the key pair from them and
stores the seed. If the save fails, the key pair is not handed out either.

## Loading

1. A missing namespace or key gives `NOT_FOUND`. Other failures to open
   the namespace give `CANNOT_OPEN`. A failed read gives `READ_FAILED`.
   A blob lookup can report a missing key when an entry of another type
   exists. The library double-checks this with `nvs_find_key()` on ESP-IDF
   5.3 and later. Older versions use `Preferences::isKey()` for this check,
   which cannot distinguish all access failures from a missing entry.
2. The blob must have one of the four sizes in the table above. This is
   checked before allocating the record. It must also have the magic,
   the format version, a CRC that matches, a payload length that agrees
   with its own length, a known content and parameter set, and the payload
   size of that content and parameter set. Otherwise: `INVALID_RECORD`.
3. A well-formed record of another parameter set is reported as such:
   `WRONG_PARAMETER_SET`.
4. From a seed, the key pair is generated again. A secret key must pass the
   hash check of FIPS 203, section 7.3, before it is given out, and its
   public key is copied out of it; a secret key that fails is `INVALID_KEY`.
5. On any failure the output buffers are zero.

The hash check does not cover `z`, the last 32 bytes of a secret key, which
ML-KEM uses only to answer an invalid ciphertext. No check can validate it:
any 32 bytes are a valid `z`. In a secret-key record `z` is protected by the
CRC alone.

The CRC detects damage, not tampering. Whoever can write the flash can write
a record that passes.

## Compatibility

This is format version 1, the only one there has been. A record with another
version number is not loaded.

The record does not depend on the Arduino core that wrote it. Records
written by firmware built with the cores 2.0.17, 3.3.12 and 4.0.0 were
loaded on an ESP32-S3 by firmware built with each of the other two; see
`docs/measurements.md`.

## What NVS does not give you

- **Confidentiality.** NVS is plain flash unless NVS encryption is enabled.
  NVS is not covered by ESP32 flash encryption; it has its own, which must
  be enabled separately. Without it, anyone who can read the flash can read
  the key.
- **Secure erase.** `eraseKeypair()` removes the entry. The bytes stay in
  flash until NVS reuses the page, and so do those of a record that a save
  replaces.
- **A replacement that always leaves a key pair.** With the Arduino cores
  3.3.12 and 4.0.0, a reset in the middle of a save that replaces a record
  left the namespace with no record in 3 of 250 resets on an ESP32-C3. NVS
  itself erased the old value when it started again; the record was never
  found damaged. It did not happen with core 2.0.17 in 500 resets.
  `docs/measurements.md` has the runs and the cause.
- **A flash page that is sound after an erase was interrupted.** On an
  ESP32-P4, a reset stopped the erase of a page that NVS was reclaiming.
  NVS found the page blank when it started again and used it as it was, and
  data written to it later did not read back right. Twice in 522 resets a
  save was refused with `WRITE_FAILED` for that, and the previous record
  was gone as well. `docs/measurements.md` has this too.
- **Protection from power cuts that has been tested.** A reset is not a
  power cut, which can leave a flash page half written, and power cuts have
  not been tested.
