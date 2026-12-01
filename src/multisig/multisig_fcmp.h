// Copyright (c) 2026, The Veylorah Project
//
// FCMP++ multisig for legacy-format (cryptonote kex) multisig accounts.
//
// - Share announcements: every signer publishes S_E = s_E G for each of its multisig private keys,
//   with a Schnorr proof of knowledge bound to the signer and the account. Collected from all N
//   signers (through export/import_multisig_info), they let each signer convert its existing key
//   shares into FROST threshold keys without a new key exchange.
// - Carrot-aware key images: L = x Hp(O), x = k_s + offset, where offset (and the T-component y)
//   is derived from the shared view key; Hp is biased for pre-Carrot outputs and unbiased for
//   Carrot outputs.
// - Thin C++ wrappers around the FROST SA/L FFI (fcmp_pp_msig.h).

#pragma once

#include <cstdint>
#include "carrot_impl/address_device.h"
#include "carrot_impl/output_opening_types.h"
#include "crypto/crypto.h"
#include "fcmp_pp/fcmp_pp_types.h"
#include "ringct/rctTypes.h"
#include "serialization/containers.h"
#include "serialization/crypto.h"
#include "serialization/serialization.h"
#include "wipeable_string.h"

#include <string>
#include <utility>
#include <vector>

namespace cryptonote { struct account_keys; }

namespace multisig
{
namespace fcmp
{
/// Public share keys of one signer, with proofs of knowledge.
struct share_announcement
{
  crypto::public_key signer;                      // signer's base public key (kex identity)
  std::vector<crypto::public_key> share_pubkeys;  // S_E = s_E G, one per local multisig privkey
  std::vector<crypto::signature> proofs;          // Schnorr signature by s_E (see share_proof_message)

  BEGIN_SERIALIZE_OBJECT()
    VERSION_FIELD(0)
    FIELD(signer)
    FIELD(share_pubkeys)
    // std::vector<crypto::signature> is serialized without a length prefix: size it from the keys
    if (!typename Archive<W>::is_saving())
    {
      if (share_pubkeys.size() > 4096) return false;
      proofs.resize(share_pubkeys.size());
    }
    else if (proofs.size() != share_pubkeys.size())
      return false;
    FIELD(proofs)
  END_SERIALIZE()
};

/// Message signed by each share key: H(domain || group spend pubkey || signer || S_E).
crypto::hash share_proof_message(const crypto::public_key &group_spend_pubkey,
  const crypto::public_key &signer,
  const crypto::public_key &share_pubkey);

/// The digest a participant signs with its multisig identity key over the exact bytes of a
/// multisig sync record (header, legacy body and share announcement).
crypto::hash sync_info_message(const std::string &transcript);

share_announcement make_share_announcement(const cryptonote::account_keys &keys,
  const crypto::public_key &signer);

/// Checks proofs, subgroup membership and uniqueness. Does not check holder counts (needs all N).
bool verify_share_announcement(const share_announcement &ann,
  const crypto::public_key &group_spend_pubkey,
  std::string &error_out);

/**
 * Convert the local cryptonote multisig keys into serialized FROST threshold keys.
 * announcements must contain one entry per signer in `sorted_signers` (including the local one).
 * Participant index of a signer = 1 + its position in `sorted_signers`.
 */
bool derive_threshold_keys(const cryptonote::account_keys &keys,
  std::uint32_t threshold,
  const std::vector<crypto::public_key> &sorted_signers,
  const crypto::public_key &local_signer,
  const std::vector<share_announcement> &announcements,
  epee::wipeable_string &keys_out,
  std::string &error_out);

bool threshold_keys_info(const epee::wipeable_string &keys,
  std::uint16_t &t,
  std::uint16_t &n,
  std::uint16_t &i,
  crypto::public_key &group_key);

/**
 * offset = x - k_s and y for an output owned by a legacy-hierarchy account, computed with the view
 * key only. Throws if the output cannot be opened or the address is not a legacy-hierarchy one.
 */
void get_output_offset_and_y(const carrot::OutputOpeningHintVariant &opening_hint,
  const carrot::address_device &addr_dev,
  const carrot::view_incoming_key_device &k_view_dev,
  crypto::secret_key &offset_out,
  crypto::secret_key &y_out);

/// k Hp(O), Hp biased (pre-Carrot) or unbiased (Carrot)
crypto::key_image partial_key_image(const crypto::secret_key &k,
  const crypto::public_key &onetime_address,
  bool use_biased_hash_to_point);

/// offset Hp(O) + sum of the distinct partial key images (own and others)
crypto::key_image composite_key_image(const crypto::secret_key &offset,
  const crypto::public_key &onetime_address,
  bool use_biased_hash_to_point,
  const std::vector<crypto::key_image> &partial_key_images);

using preprocess_t = std::string; // FCMP_PP_MSIG_PREPROCESS_SIZE bytes

struct sal_session_params
{
  const epee::wipeable_string *keys;
  crypto::secret_key offset;
  crypto::hash signable_tx_hash;
  FcmpRerandomizedOutputCompressed rerandomized_output;
  crypto::secret_key y;
};

/// Round 1. seed_out is SECRET and single use.
bool sal_preprocess(const sal_session_params &p, preprocess_t &preprocess_out, crypto::secret_key &seed_out,
  std::string &error_out);

/// Round 2. others: (participant index, preprocess)
bool sal_sign(const sal_session_params &p,
  const crypto::secret_key &seed,
  const preprocess_t &own_preprocess,
  const std::vector<std::pair<std::uint16_t, preprocess_t>> &others,
  rct::key &share_out,
  std::string &error_out);

/// Aggregate. On an invalid share, returns false and sets blamed_out (participant index, 0 = none).
bool sal_complete(const sal_session_params &p,
  const crypto::secret_key &seed,
  const preprocess_t &own_preprocess,
  const std::vector<std::pair<std::uint16_t, preprocess_t>> &others,
  const std::vector<rct::key> &other_shares,
  fcmp_pp::FcmpPpSalProof &sal_proof_out,
  crypto::key_image &key_image_out,
  std::uint16_t &blamed_out,
  std::string &error_out);

std::string error_string(int code);
} //namespace fcmp
} //namespace multisig
