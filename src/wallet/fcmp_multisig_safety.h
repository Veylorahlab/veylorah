// Copyright (c) 2026, The Veylorah Project
//
// Nonce safety for FCMP++ multisig:
//
// 1. Process-local eligibility. A FROST nonce seed read back from the wallet cache is never usable.
//    Restoring an open wallet therefore fails closed even if every journal is restored with it;
//    an unfinished signing round must be proposed again after the wallet is reopened.
// 2. Anti-rollback journal. Using a seed a second time with a different co-signer commitment set
//    leaks the signer's key share. Every use of an eligible stored seed is therefore recorded,
//    *before* the seed is used, in append-only journals next to the wallet and in a per-user
//    directory. A seed whose journal entry exists is never used again. Entries contain no secret.
// 3. Expiry of unusable or stale nonce records: records read back from storage, records older than
//    a maximum age, and records whose output is no longer unspent are wiped. Wiping a nonce can
//    only cost liveness (the payout must be proposed again), never safety.

#pragma once

#include "crypto/crypto.h"
#include "crypto/hash.h"
#include "fcmp_multisig_types.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace tools
{
namespace wallet
{
namespace fcmp_safety
{
/// 720 blocks = one day at the 120 s Veylorah block target.
static constexpr std::uint64_t NONCE_MAX_AGE_BLOCKS = 720;
static constexpr const char JOURNAL_HEADER[] = "Veylorah FCMP++ multisig nonce journal v1";

/// Reject a signing batch that repeats any transaction or input identity. This must run before the
/// caller reads or mutates its nonce cache.
bool validate_unique_signing_batch(const fcmp_msig_tx_set &set, std::string &error_out);

/// Public identifier of one use of a stored nonce: H(domain || signer || signable tx hash || output || commitment)
crypto::hash journal_entry_id(const crypto::public_key &signer,
  const crypto::hash &signable_tx_hash,
  const crypto::public_key &onetime_address,
  const std::string &own_preprocess);

/// True if `id` is recorded in any of the journals. A missing file counts as empty; any other read
/// problem is an error (fail closed: returns true and sets error_out).
bool journal_contains(const std::vector<std::string> &paths, const crypto::hash &id, std::string &error_out);

/// Append ids to every journal and flush them to stable storage. Returns false (error_out set) if
/// any journal cannot be written; the caller must then not use the nonces.
bool journal_append(const std::vector<std::string> &paths, const std::vector<crypto::hash> &ids, std::string &error_out);

/// Check that none of `ids` has already been recorded, then append all of them while holding a file
/// lock on the last path, which is the journal shared by every copy of the wallet. Returns false
/// with `already_used_out` set for a prior use, or with `error_out` set for invalid input, a lock
/// held by another process, or an I/O failure.
bool journal_check_and_append(const std::vector<std::string> &paths,
  const std::vector<crypto::hash> &ids,
  bool &already_used_out,
  std::string &error_out);

/// Remove (and wipe) nonce records read back from storage, older than max_age blocks, or whose output
/// is no longer spendable by this wallet (`output_live` false). Returns the number removed.
std::size_t purge_stale_nonces(fcmp_msig_state &state,
  std::uint64_t current_height,
  std::uint64_t max_age,
  const std::function<bool(const crypto::public_key &onetime_address)> &output_live);
} //namespace fcmp_safety
} //namespace wallet
} //namespace tools
