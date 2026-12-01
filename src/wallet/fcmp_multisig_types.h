// Copyright (c) 2026, The Veylorah Project
//
// Wallet-side data for FCMP++ multisig (legacy-format multisig accounts, FROST SA/L).
// See docs/veylorah/MULTISIG-STATUS.md and docs/veylorah/MULTISIG-CAIRNPORT-SPEC.md.

#pragma once

#include <cstdint>
#include "carrot_impl/carrot_offchain_serialization.h"
#include "carrot_impl/tx_proposal.h"
#include "crypto/crypto.h"
#include "multisig/multisig_fcmp.h"
#include "ringct/rctTypes.h"
#include "serialization/containers.h"
#include "serialization/crypto.h"
#include "serialization/serialization.h"
#include "serialization/string.h"

#include <string>
#include <vector>

// Prefix of FCMP++ multisig transaction sets (the legacy CLSAG set uses MULTISIG_UNSIGNED_TX_PREFIX).
#define VEYLORAH_FCMP_MULTISIG_TX_PREFIX "Veylorah FCMP++ multisig tx set\001"
// Marker that introduces the share announcement, signed by the participant, appended to
// export_multisig_info data.
#define VEYLORAH_FCMP_MULTISIG_INFO_EXT "VeyFCMPmsig2"

namespace tools
{
namespace wallet
{
/// A FROST round-1 nonce this wallet committed to and must keep until it signs (SECRET).
struct fcmp_msig_nonce_record
{
  crypto::hash signable_tx_hash;
  crypto::public_key onetime_address;
  std::string preprocess;       // public commitment recorded in the tx set
  crypto::secret_key seed;      // single-use nonce seed (bound to this session inside the FFI)
  std::uint64_t created_height;
  // Never stored. A nonce read back from a wallet cache, which may be a restored backup, must
  // not become usable again; the signing round has to be proposed again instead.
  bool usable_in_current_process = false;

  BEGIN_SERIALIZE_OBJECT()
    VERSION_FIELD(0)
    FIELD(signable_tx_hash)
    FIELD(onetime_address)
    FIELD(preprocess)
    FIELD(seed)
    VARINT_FIELD(created_height)
    if (!typename Archive<W>::is_saving())
      usable_in_current_process = false;
  END_SERIALIZE()
};

/// Persistent FCMP++ multisig state, stored in the (encrypted) wallet cache.
struct fcmp_msig_state
{
  std::vector<multisig::fcmp::share_announcement> announcements; // from every signer, incl. local
  std::vector<fcmp_msig_nonce_record> nonces;

  BEGIN_SERIALIZE_OBJECT()
    VERSION_FIELD(0)
    FIELD(announcements)
    FIELD(nonces)
  END_SERIALIZE()
};

struct fcmp_msig_input
{
  crypto::public_key onetime_address;
  crypto::key_image key_image;
  std::string rerandomized_output;          // FcmpRerandomizedOutputCompressed, 256 bytes
  std::vector<std::uint16_t> preprocess_signers;
  std::vector<std::string> preprocesses;    // FCMP_PP_MSIG_PREPROCESS_SIZE each
  std::vector<std::uint16_t> share_signers;
  std::vector<rct::key> shares;
  std::string sal_proof;                    // set once aggregated

  BEGIN_SERIALIZE_OBJECT()
    VERSION_FIELD(0)
    FIELD(onetime_address)
    FIELD(key_image)
    FIELD(rerandomized_output)
    FIELD(preprocess_signers)
    FIELD(preprocesses)
    FIELD(share_signers)
    FIELD(shares)
    FIELD(sal_proof)
  END_SERIALIZE()
};

struct fcmp_msig_tx
{
  carrot::CarrotTransactionProposalV1 proposal;
  crypto::hash signable_tx_hash;
  std::vector<fcmp_msig_input> inputs;      // consensus (sorted key image) order
  std::string final_tx;                     // serialized transaction once complete

  BEGIN_SERIALIZE_OBJECT()
    VERSION_FIELD(0)
    FIELD(proposal)
    FIELD(signable_tx_hash)
    FIELD(inputs)
    FIELD(final_tx)
  END_SERIALIZE()
};

struct fcmp_msig_tx_set
{
  std::vector<fcmp_msig_tx> txs;
  std::uint16_t proposer;                   // participant index of the proposer
  std::uint32_t threshold;

  BEGIN_SERIALIZE_OBJECT()
    MAGIC_FIELD("Veylorah FCMP++ multisig tx set")
    VERSION_FIELD(0)
    FIELD(txs)
    FIELD(proposer)
    FIELD(threshold)
  END_SERIALIZE()
};
} //namespace wallet
} //namespace tools
