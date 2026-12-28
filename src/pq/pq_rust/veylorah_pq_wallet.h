/* Copyright (c) 2026, The Veylorah Project
 *
 * C interface of the wallet's half of post-quantum (experimental, testnet only) payments:
 * keys, encrypted notes and the prover. Implemented in src/prover/ffi.rs, behind the
 * crate's `prover` feature. The node's verifier (veylorah_pq.h) does not use any of it.
 *
 * Every function returns VEY_PQ_OK (0) on success and writes nothing to its outputs
 * otherwise. All keys come from one 32-byte seed, which must be random, must be kept as
 * carefully as a spend key, and must not be derived from any elliptic-curve secret.
 */
#ifndef VEYLORAH_PQ_WALLET_H
#define VEYLORAH_PQ_WALLET_H

#include <stddef.h>
#include <stdint.h>

#include "veylorah_pq.h"

#ifdef __cplusplus
extern "C" {
#endif

#define VEY_PQ_SEED_LEN 32
#define VEY_PQ_ADDRESS_LEN 1280 /* owner 32 | recovery 32 | ML-KEM-768 key 1184 | X25519 key 32 */
#define VEY_PQ_PACKET_LEN 1188  /* one encrypted note */
#define VEY_PQ_PACKET_1_AT 208  /* offset of the payment's note in a frame */
#define VEY_PQ_PACKET_2_AT 1396 /* offset of the change note in a frame */

#define VEY_PQ_WALLET_ARGUMENT 1  /* null pointer, wrong length or unknown profile */
#define VEY_PQ_WALLET_INTERNAL 6  /* internal failure */
#define VEY_PQ_WALLET_BALANCE 16  /* amounts do not balance, or first input or payment is zero */
#define VEY_PQ_WALLET_NOTE 17     /* an input is not this wallet's note at that tree position */
#define VEY_PQ_WALLET_ADDRESS 18  /* malformed recipient address */
#define VEY_PQ_WALLET_OVERSIZE 19 /* the proof does not fit the frame */
#define VEY_PQ_WALLET_PROVE 20    /* proving failed, or the frame did not pass the verifier */
#define VEY_PQ_WALLET_NOT_MINE 21 /* packet not for this wallet, or it does not open the commitment */

/* A note to spend. */
typedef struct vey_pq_input
{
  uint64_t index;                   /* position of its leaf in the note tree */
  uint64_t amount;                  /* atomic units */
  uint8_t nonce[VEY_PQ_DIGEST_LEN]; /* the note's nonce */
} vey_pq_input;

/* out = the address of the wallet with this seed. */
int32_t vey_pq_wallet_address(const uint8_t seed[VEY_PQ_SEED_LEN], uint8_t out[VEY_PQ_ADDRESS_LEN]);

/* The wallet's deposit number `counter`: the note's nonce, and the opening digest that the
 * deposit transaction carries. The note's leaf is vey_pq_note_leaf(opening, amount). */
int32_t vey_pq_wallet_deposit(const uint8_t seed[VEY_PQ_SEED_LEN], uint64_t counter,
                              uint8_t nonce[VEY_PQ_DIGEST_LEN], uint8_t opening[VEY_PQ_DIGEST_LEN]);

/* tag = the spent tag of the wallet's note with this leaf. */
int32_t vey_pq_wallet_tag(const uint8_t seed[VEY_PQ_SEED_LEN], const uint8_t leaf[VEY_PQ_DIGEST_LEN],
                          uint8_t tag[VEY_PQ_DIGEST_LEN]);

/* Tries to open one encrypted note. magic is the first 16 bytes of the frame. Succeeds only
 * if the packet decrypts with the wallet's keys AND the note it holds, recomputed, is the
 * commitment given. Nothing may be credited on any other evidence. */
int32_t vey_pq_wallet_receive(const uint8_t seed[VEY_PQ_SEED_LEN], const uint8_t magic[16],
                              const uint8_t packet[VEY_PQ_PACKET_LEN],
                              const uint8_t commitment[VEY_PQ_DIGEST_LEN],
                              uint8_t nonce[VEY_PQ_DIGEST_LEN], uint64_t *amount);

/* root = root of the note tree over count leaves (count * 32 bytes, in chain order). */
int32_t vey_pq_wallet_root(const uint8_t *leaves, uint64_t count, uint8_t root[VEY_PQ_DIGEST_LEN]);

/* Builds and proves one payment: spends input_count (1 or 2) notes of the wallet, pays `pay`
 * to `recipient`, returns `change` to the wallet and leaves `fee` as the public fee.
 * inputs = pay + change + fee, and the first input and `pay` must not be zero. `leaves` is
 * every leaf of the note tree, in chain order, up to the end of a recent block. `context`
 * is the frame's transaction context. frame_len must be the profile's frame length.
 * Takes seconds and gigabytes of memory. The finished frame has been checked with the
 * consensus verifier. */
int32_t vey_pq_wallet_pay(uint8_t profile, const uint8_t network[VEY_PQ_NETWORK_TAG_LEN],
                          const uint8_t seed[VEY_PQ_SEED_LEN],
                          const uint8_t *leaves, uint64_t leaf_count,
                          const vey_pq_input *inputs, size_t input_count,
                          const uint8_t recipient[VEY_PQ_ADDRESS_LEN],
                          uint64_t pay, uint64_t change, uint64_t fee,
                          const uint8_t context[VEY_PQ_CONTEXT_LEN],
                          uint8_t *frame, size_t frame_len);

#ifdef __cplusplus
}
#endif

#endif /* VEYLORAH_PQ_WALLET_H */
