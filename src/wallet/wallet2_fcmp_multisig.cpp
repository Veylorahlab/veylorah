// Copyright (c) 2026, The Veylorah Project
//
// FCMP++ multisig for legacy-format multisig accounts: transaction proposal, co-signer
// verification, FROST SA/L rounds, aggregation and FCMP/BP+ finalisation.
//
// Message flow (t-of-n) and nonce rule: see docs/veylorah/MULTISIG-CAIRNPORT-SPEC.md and
// docs/veylorah/MULTISIG-STATUS.md.

#include "wallet2.h"

#include "carrot_core/payment_proposal.h"
#include "carrot_impl/format_utils.h"
#include "carrot_impl/key_image_device_precomputed.h"
#include "carrot_impl/output_opening_types.h"
#include "carrot_impl/tx_builder_inputs.h"
#include "carrot_impl/tx_builder_outputs.h"
#include "common/apply_permutation.h"
#include "cryptonote_basic/cryptonote_format_utils.h"
#include "fcmp_pp/fcmp_pp_rust/fcmp_pp_msig.h"
#include "memwipe.h"
#include "multisig/multisig_fcmp.h"
#include "ringct/rctOps.h"
#include "ringct/rctSigs.h"
#include "scope_guard.h"
#include "serialization/binary_utils.h"
#include "tx_builder.h"
#include "wallet_errors.h"
#include "fcmp_multisig_safety.h"
#include "common/util.h"
#include "net/http_client.h"
#include "storages/http_abstract_invoke.h"
#include "rpc/core_rpc_server_commands_defs.h"
#include <boost/filesystem.hpp>
#include <chrono>

#include <algorithm>
#include <boost/multiprecision/cpp_int.hpp>
#include <unordered_set>

#undef VEYLORAH_DEFAULT_LOG_CATEGORY
#define VEYLORAH_DEFAULT_LOG_CATEGORY "wallet.wallet2.fcmp_multisig"

namespace tools
{
struct wallet2::fcmp_msig_prepared_input
{
  std::size_t transfer_index;
  carrot::OutputOpeningHintVariant hint;
  crypto::secret_key offset;
  crypto::secret_key y;
  FcmpRerandomizedOutputCompressed rerandomized_output;
};
//----------------------------------------------------------------------------------------------------
namespace
{
template <typename T>
std::string to_blob(const T &obj)
{
  std::string blob;
  T copy = obj;
  CHECK_AND_ASSERT_THROW_MES(::serialization::dump_binary(copy, blob), "serialization failed");
  return blob;
}

struct nonce_seed_holder
{
  crypto::secret_key seed;
  nonce_seed_holder() { memwipe(&seed, sizeof(seed)); }
  ~nonce_seed_holder() { memwipe(&seed, sizeof(seed)); }
};

bool contains(const std::vector<std::uint16_t> &v, const std::uint16_t x)
{
  return std::find(v.begin(), v.end(), x) != v.end();
}
} //anonymous namespace
//----------------------------------------------------------------------------------------------------
bool wallet2::is_fcmp_multisig_tx_str(const std::string &s)
{
  const size_t len = strlen(VEYLORAH_FCMP_MULTISIG_TX_PREFIX);
  return s.size() >= len && 0 == memcmp(s.data(), VEYLORAH_FCMP_MULTISIG_TX_PREFIX, len);
}
//----------------------------------------------------------------------------------------------------
std::vector<std::string> wallet2::fcmp_multisig_journal_paths() const
{
  // 1) next to the wallet file; 2) per-user directory, keyed by account and signer, so that restoring
  //    the wallet directory from a backup does not restore the journal as well.
  std::vector<std::string> paths;
  if (!m_wallet_file.empty())
    paths.push_back(m_wallet_file + ".fcmp-msig-journal");
  const char *env_dir = std::getenv("VEYLORAH_FCMP_MSIG_JOURNAL_DIR");
  const std::string dir = (env_dir && *env_dir) ? std::string(env_dir)
    : (boost::filesystem::path(tools::get_default_data_dir()) / "fcmp-msig-journal").string();
  const crypto::public_key signer = get_multisig_signer_public_key();
  std::string id_data;
  id_data.append(reinterpret_cast<const char*>(&get_account().get_keys().m_account_address.m_spend_public_key), 32);
  id_data.append(reinterpret_cast<const char*>(&signer), 32);
  paths.push_back((boost::filesystem::path(dir) /
    (epee::string_tools::pod_to_hex(crypto::cn_fast_hash(id_data.data(), id_data.size())) + ".journal")).string());
  return paths;
}
//----------------------------------------------------------------------------------------------------
void wallet2::fcmp_multisig_require_unspent_on_daemon(const std::vector<crypto::key_image> &key_images)
{
  // Second anti-rollback layer: a stored nonce is only used while none of the inputs is spent on
  // chain or pending in the pool. Fails closed if the daemon cannot be asked.
  if (key_images.empty())
    return;
  cryptonote::COMMAND_RPC_IS_KEY_IMAGE_SPENT::request req = AUTO_VAL_INIT(req);
  cryptonote::COMMAND_RPC_IS_KEY_IMAGE_SPENT::response resp = AUTO_VAL_INIT(resp);
  for (const crypto::key_image &ki : key_images)
    req.key_images.push_back(epee::string_tools::pod_to_hex(ki));
  bool r = false;
  {
    const boost::lock_guard<boost::recursive_mutex> lock{m_daemon_rpc_mutex};
    r = epee::net_utils::invoke_http_json("/is_key_image_spent", req, resp, *m_http_client, std::chrono::minutes(3));
  }
  THROW_WALLET_EXCEPTION_IF(!r || resp.status != CORE_RPC_STATUS_OK || resp.spent_status.size() != key_images.size(),
    error::wallet_internal_error,
    "FCMP++ multisig: cannot confirm with the daemon that the inputs are unspent; refusing to use a stored nonce");
  for (std::size_t i = 0; i < key_images.size(); ++i)
    THROW_WALLET_EXCEPTION_IF(resp.spent_status[i] != 0, error::wallet_internal_error,
      std::string("FCMP++ multisig: an input of this transaction is already ") +
      (resp.spent_status[i] == 2 ? "pending in the transaction pool" : "spent on chain") +
      "; refusing to use a stored nonce (was the wallet restored from a backup?). Create a new transfer");
}
//----------------------------------------------------------------------------------------------------
std::size_t wallet2::fcmp_multisig_expire_nonces()
{
  return wallet::fcmp_safety::purge_stale_nonces(m_fcmp_msig_state, get_blockchain_current_height(),
    wallet::fcmp_safety::NONCE_MAX_AGE_BLOCKS,
    [this](const crypto::public_key &ota){
      const auto it = m_pub_keys.find(ota);
      return it != m_pub_keys.end() && it->second < m_transfers.size() && !m_transfers[it->second].m_spent;
    });
}
//----------------------------------------------------------------------------------------------------
std::vector<crypto::public_key> wallet2::fcmp_multisig_sorted_signers() const
{
  std::vector<crypto::public_key> signers = m_multisig_signers;
  std::sort(signers.begin(), signers.end());
  return signers;
}
//----------------------------------------------------------------------------------------------------
multisig::fcmp::share_announcement wallet2::fcmp_multisig_local_announcement() const
{
  return multisig::fcmp::make_share_announcement(get_account().get_keys(), get_multisig_signer_public_key());
}
//----------------------------------------------------------------------------------------------------
bool wallet2::fcmp_multisig_keys_ready(std::string *reason) const
{
  if (!m_multisig)
  {
    if (reason) *reason = "wallet is not multisig";
    return false;
  }
  const crypto::public_key local = get_multisig_signer_public_key();
  std::size_t missing = 0;
  for (const crypto::public_key &signer : m_multisig_signers)
  {
    if (signer == local)
      continue;
    const bool found = std::any_of(m_fcmp_msig_state.announcements.begin(), m_fcmp_msig_state.announcements.end(),
      [&](const multisig::fcmp::share_announcement &a){ return a.signer == signer; });
    if (!found)
      ++missing;
  }
  if (missing)
  {
    if (reason)
      *reason = "multisig info (with FCMP++ share keys) missing from " + std::to_string(missing) +
        " signer(s): every signer must export_multisig_info once and every other signer import it";
    return false;
  }
  return true;
}
//----------------------------------------------------------------------------------------------------
void wallet2::fcmp_multisig_derive_keys(epee::wipeable_string &keys_out, std::uint16_t &my_index) const
{
  std::string reason;
  THROW_WALLET_EXCEPTION_IF(!fcmp_multisig_keys_ready(&reason), error::wallet_internal_error, reason);
  std::vector<multisig::fcmp::share_announcement> anns;
  const crypto::public_key local = get_multisig_signer_public_key();
  for (const auto &a : m_fcmp_msig_state.announcements)
    if (a.signer != local)
      anns.push_back(a);
  anns.push_back(fcmp_multisig_local_announcement());

  std::string error;
  THROW_WALLET_EXCEPTION_IF(!multisig::fcmp::derive_threshold_keys(get_account().get_keys(), m_multisig_threshold,
      fcmp_multisig_sorted_signers(), local, anns, keys_out, error),
    error::wallet_internal_error, "FCMP++ multisig keys: " + error);

  std::uint16_t t = 0, n = 0;
  crypto::public_key group_key;
  THROW_WALLET_EXCEPTION_IF(!multisig::fcmp::threshold_keys_info(keys_out, t, n, my_index, group_key),
    error::wallet_internal_error, "FCMP++ multisig keys: invalid threshold keys");
  THROW_WALLET_EXCEPTION_IF(group_key != get_account().get_keys().m_account_address.m_spend_public_key ||
      t != m_multisig_threshold || n != m_multisig_signers.size(),
    error::wallet_internal_error, "FCMP++ multisig keys: do not match this account");
}
//----------------------------------------------------------------------------------------------------
void wallet2::fcmp_multisig_verify_tx(const wallet::fcmp_msig_tx &tx,
  std::vector<fcmp_msig_prepared_input> &prepared_out,
  std::vector<carrot::RCTOutputEnoteProposal> &enotes_out,
  carrot::encrypted_payment_id_t &pid_out) const
{
  prepared_out.clear();
  const carrot::CarrotTransactionProposalV1 &proposal = tx.proposal;
  const std::size_t n_inputs = proposal.input_proposals.size();
  THROW_WALLET_EXCEPTION_IF(n_inputs == 0 || n_inputs != tx.inputs.size(), error::wallet_internal_error,
    "FCMP++ multisig tx: input count mismatch");

  // 1. every input is one of our own unspent outputs with an imported (complete) key image, and
  //    the proposal's opening hint equals the one rebuilt from our own scan of the chain
  std::unordered_map<crypto::public_key, crypto::key_image> ki_map;
  std::unordered_map<crypto::public_key, std::size_t> idx_map;
  boost::multiprecision::uint128_t in_sum = 0;
  for (const carrot::InputProposalV1 &ip : proposal.input_proposals)
  {
    const crypto::public_key &ota = carrot::onetime_address_ref(ip);
    const auto it = m_pub_keys.find(ota);
    THROW_WALLET_EXCEPTION_IF(it == m_pub_keys.end() || it->second >= m_transfers.size(), error::wallet_internal_error,
      "FCMP++ multisig tx spends an output this wallet does not own");
    const transfer_details &td = m_transfers[it->second];
    THROW_WALLET_EXCEPTION_IF(!td.m_key_image_known || td.m_key_image_partial, error::multisig_import_needed);
    THROW_WALLET_EXCEPTION_IF(td.m_spent, error::wallet_internal_error, "FCMP++ multisig tx spends an already spent output");
    THROW_WALLET_EXCEPTION_IF(td.m_frozen, error::wallet_internal_error, "Will not sign multisig tx containing frozen outputs");
    const carrot::OutputOpeningHintVariant local_hint = wallet::make_sal_opening_hint_from_transfer_details(td);
    THROW_WALLET_EXCEPTION_IF(to_blob(local_hint) != to_blob(ip), error::wallet_internal_error,
      "FCMP++ multisig tx input does not match the local view of that output");
    THROW_WALLET_EXCEPTION_IF(!ki_map.emplace(ota, td.m_key_image).second, error::wallet_internal_error,
      "FCMP++ multisig tx spends the same output twice");
    idx_map[ota] = it->second;
    in_sum += td.amount();
  }

  // 2. key images (ours) in consensus order, matching the set
  const carrot::key_image_device_precompted ki_dev(std::move(ki_map));
  std::vector<crypto::key_image> sorted_ki;
  std::vector<std::size_t> order;
  carrot::get_sorted_input_key_images_from_proposal_v1(proposal, ki_dev, sorted_ki, &order);
  for (std::size_t i = 0; i < n_inputs; ++i)
  {
    const crypto::public_key &ota = carrot::onetime_address_ref(proposal.input_proposals.at(order.at(i)));
    THROW_WALLET_EXCEPTION_IF(tx.inputs[i].key_image != sorted_ki[i] || tx.inputs[i].onetime_address != ota,
      error::wallet_internal_error, "FCMP++ multisig tx: key image / input order mismatch");
  }

  // 3. outputs and signable hash rebuilt from our own view key
  const auto k_view_dev = get_view_incoming_key_device();
  carrot::get_output_enote_proposals_from_proposal_v1(proposal, nullptr, k_view_dev.get(), sorted_ki.at(0),
    enotes_out, pid_out);
  crypto::hash signable_tx_hash;
  carrot::make_signable_tx_hash_from_proposal_v1(proposal, nullptr, k_view_dev.get(), sorted_ki, signable_tx_hash);
  THROW_WALLET_EXCEPTION_IF(signable_tx_hash != tx.signable_tx_hash, error::wallet_internal_error,
    "FCMP++ multisig tx: signable transaction hash does not match the proposal (tampered tx set)");

  // 4. amounts balance: inputs (from our scan) = outputs + fee
  boost::multiprecision::uint128_t out_sum = proposal.fee;
  rct::key out_commitments = rct::scalarmultH(rct::d2h(proposal.fee));
  for (const carrot::RCTOutputEnoteProposal &e : enotes_out)
  {
    out_sum += e.amount;
    rct::addKeys(out_commitments, out_commitments, rct::pt2rct(e.enote.amount_commitment));
  }
  THROW_WALLET_EXCEPTION_IF(in_sum != out_sum, error::wallet_internal_error,
    "FCMP++ multisig tx: inputs do not balance outputs + fee");

  // 5. re-randomized inputs: valid for each output, commitments balance
  rct::key in_commitments = rct::identity();
  const auto addr_dev = get_address_device();
  for (std::size_t i = 0; i < n_inputs; ++i)
  {
    const wallet::fcmp_msig_input &in = tx.inputs[i];
    fcmp_msig_prepared_input p;
    p.transfer_index = idx_map.at(in.onetime_address);
    p.hint = proposal.input_proposals.at(order.at(i));
    THROW_WALLET_EXCEPTION_IF(in.rerandomized_output.size() != sizeof(FcmpRerandomizedOutputCompressed),
      error::wallet_internal_error, "FCMP++ multisig tx: bad rerandomized output");
    memcpy(&p.rerandomized_output, in.rerandomized_output.data(), sizeof(FcmpRerandomizedOutputCompressed));
    THROW_WALLET_EXCEPTION_IF(!carrot::verify_rerandomized_output_basic(p.rerandomized_output, in.onetime_address,
        carrot::amount_commitment_ref(p.hint), carrot::use_biased_hash_to_point(p.hint)),
      error::wallet_internal_error, "FCMP++ multisig tx: rerandomized output does not match the spent output");
    rct::key c_tilde;
    memcpy(c_tilde.bytes, p.rerandomized_output.input.C_tilde, 32);
    rct::addKeys(in_commitments, in_commitments, c_tilde);
    multisig::fcmp::get_output_offset_and_y(p.hint, *addr_dev, *k_view_dev, p.offset, p.y);
    prepared_out.push_back(std::move(p));
  }
  THROW_WALLET_EXCEPTION_IF(!(in_commitments == out_commitments), error::wallet_internal_error,
    "FCMP++ multisig tx: rerandomized input commitments do not balance the outputs");
}
//----------------------------------------------------------------------------------------------------
std::string wallet2::save_fcmp_multisig_tx_set(const fcmp_msig_tx_set &set) const
{
  std::string blob = to_blob(set);
  const std::string ciphertext = encrypt_with_view_secret_key(blob);
  memwipe(&blob[0], blob.size());
  return std::string(VEYLORAH_FCMP_MULTISIG_TX_PREFIX) + ciphertext;
}
//----------------------------------------------------------------------------------------------------
bool wallet2::parse_fcmp_multisig_tx_set(const std::string &s, fcmp_msig_tx_set &set) const
{
  if (!is_fcmp_multisig_tx_str(s))
    return false;
  std::string plain;
  try
  {
    plain = decrypt_with_view_secret_key(std::string(s, strlen(VEYLORAH_FCMP_MULTISIG_TX_PREFIX)));
  }
  catch (const std::exception &e)
  {
    MERROR("Failed to decrypt FCMP++ multisig tx set: " << e.what());
    return false;
  }
  bool ok = false;
  try
  {
    binary_archive<false> ar{epee::strspan<std::uint8_t>(plain)};
    ok = ::serialization::serialize(ar, set) && ::serialization::check_stream_state(ar);
  }
  catch (...) { ok = false; }
  if (!plain.empty())
    memwipe(&plain[0], plain.size());
  if (!ok)
  {
    MERROR("Failed to parse FCMP++ multisig tx set");
    return false;
  }
  return true;
}
//----------------------------------------------------------------------------------------------------
std::string wallet2::fcmp_multisig_propose(const std::vector<pending_tx> &ptx_vector)
{
  THROW_WALLET_EXCEPTION_IF(!m_multisig, error::wallet_internal_error, "Wallet is not multisig");
  THROW_WALLET_EXCEPTION_IF(ptx_vector.empty(), error::wallet_internal_error, "No tx found");

  fcmp_multisig_expire_nonces();
  epee::wipeable_string keys;
  std::uint16_t me = 0;
  fcmp_multisig_derive_keys(keys, me);

  fcmp_msig_tx_set set;
  set.proposer = me;
  set.threshold = m_multisig_threshold;

  const auto k_view_dev = get_view_incoming_key_device();
  const auto addr_dev = get_address_device();
  std::vector<wallet::fcmp_msig_nonce_record> new_nonces;
  const epee::scope_guard nonce_wiper([&]{ for (auto &r : new_nonces) memwipe(&r.seed, sizeof(r.seed)); });

  for (const pending_tx &ptx : ptx_vector)
  {
    const auto *proposal = std::get_if<carrot::CarrotTransactionProposalV1>(&ptx.construction_data);
    THROW_WALLET_EXCEPTION_IF(proposal == nullptr, error::wallet_internal_error,
      "Cannot mix pre-FCMP++ and FCMP++ multisig transactions");

    wallet::fcmp_msig_tx tx;
    tx.proposal = *proposal;

    // key images (composite, imported), enotes, signable hash
    std::unordered_map<crypto::public_key, crypto::key_image> ki_map;
    for (const carrot::InputProposalV1 &ip : proposal->input_proposals)
    {
      const crypto::public_key &ota = carrot::onetime_address_ref(ip);
      const auto it = m_pub_keys.find(ota);
      THROW_WALLET_EXCEPTION_IF(it == m_pub_keys.end(), error::wallet_internal_error, "unknown input");
      const transfer_details &td = m_transfers[it->second];
      THROW_WALLET_EXCEPTION_IF(!td.m_key_image_known || td.m_key_image_partial, error::multisig_import_needed);
      ki_map[ota] = td.m_key_image;
    }
    const carrot::key_image_device_precompted ki_dev(std::move(ki_map));
    std::vector<crypto::key_image> sorted_ki;
    std::vector<std::size_t> order;
    carrot::get_sorted_input_key_images_from_proposal_v1(tx.proposal, ki_dev, sorted_ki, &order);
    std::vector<carrot::RCTOutputEnoteProposal> enotes;
    carrot::encrypted_payment_id_t pid;
    carrot::get_output_enote_proposals_from_proposal_v1(tx.proposal, nullptr, k_view_dev.get(), sorted_ki.at(0),
      enotes, pid);
    carrot::make_signable_tx_hash_from_proposal_v1(tx.proposal, nullptr, k_view_dev.get(), sorted_ki,
      tx.signable_tx_hash);

    // fresh re-randomizations (balanced), sorted into consensus order
    std::vector<FcmpRerandomizedOutputCompressed> rerand = carrot::generate_rerandomized_inputs_nonrefundable(
      epee::to_span(enotes), epee::to_span(tx.proposal.input_proposals), *addr_dev, nullptr, *k_view_dev);
    tools::apply_permutation(order, rerand);
    for (std::size_t i = 0; i < sorted_ki.size(); ++i)
    {
      wallet::fcmp_msig_input in;
      in.onetime_address = carrot::onetime_address_ref(tx.proposal.input_proposals.at(order.at(i)));
      in.key_image = sorted_ki[i];
      in.rerandomized_output.assign(reinterpret_cast<const char*>(&rerand[i]), sizeof(rerand[i]));
      tx.inputs.push_back(std::move(in));
    }
    memwipe(rerand.data(), rerand.size() * sizeof(rerand[0]));

    // the proposer runs exactly the checks every co-signer runs
    std::vector<fcmp_msig_prepared_input> prepared;
    fcmp_multisig_verify_tx(tx, prepared, enotes, pid);

    // round 1 for the proposer
    for (std::size_t i = 0; i < prepared.size(); ++i)
    {
      multisig::fcmp::sal_session_params params{&keys, prepared[i].offset, tx.signable_tx_hash,
        prepared[i].rerandomized_output, prepared[i].y};
      wallet::fcmp_msig_nonce_record rec;
      std::string error;
      THROW_WALLET_EXCEPTION_IF(!multisig::fcmp::sal_preprocess(params, rec.preprocess, rec.seed, error),
        error::wallet_internal_error, "FCMP++ multisig preprocess failed: " + error);
      rec.signable_tx_hash = tx.signable_tx_hash;
      rec.onetime_address = tx.inputs[i].onetime_address;
      rec.created_height = get_blockchain_current_height();
      rec.usable_in_current_process = true;
      tx.inputs[i].preprocess_signers.push_back(me);
      tx.inputs[i].preprocesses.push_back(rec.preprocess);
      new_nonces.push_back(rec);
      memwipe(&prepared[i].offset, sizeof(crypto::secret_key));
      memwipe(&prepared[i].y, sizeof(crypto::secret_key));
    }
    set.txs.push_back(std::move(tx));
  }

  // Store the nonce records before the commitments leave this wallet. They stay usable in this
  // process only: reading them back from storage clears that, after a close or a restore.
  for (auto &r : new_nonces)
    m_fcmp_msig_state.nonces.push_back(r);
  store();

  MINFO("FCMP++ multisig: proposed " << set.txs.size() << " transaction(s) as signer " << me);
  return save_fcmp_multisig_tx_set(set);
}
//----------------------------------------------------------------------------------------------------
void wallet2::sign_fcmp_multisig_tx(fcmp_msig_tx_set &set, std::vector<crypto::hash> &txids_out)
{
  txids_out.clear();
  THROW_WALLET_EXCEPTION_IF(!m_multisig, error::wallet_internal_error, "Wallet is not multisig");
  THROW_WALLET_EXCEPTION_IF(set.txs.empty(), error::wallet_internal_error, "No tx found");
  THROW_WALLET_EXCEPTION_IF(set.threshold != m_multisig_threshold, error::wallet_internal_error,
    "FCMP++ multisig tx set threshold does not match this wallet");
  const std::uint16_t t = static_cast<std::uint16_t>(m_multisig_threshold);
  const std::uint16_t n = static_cast<std::uint16_t>(m_multisig_signers.size());

  std::string batch_error;
  THROW_WALLET_EXCEPTION_IF(!wallet::fcmp_safety::validate_unique_signing_batch(set, batch_error),
    error::wallet_internal_error, "FCMP++ multisig tx set: " + batch_error);

  epee::wipeable_string keys;
  std::uint16_t me = 0;
  fcmp_multisig_derive_keys(keys, me);
  const std::vector<crypto::public_key> sorted_signers = fcmp_multisig_sorted_signers();
  const crypto::public_key local_signer = get_multisig_signer_public_key();

  // pass 1: verify everything and decide what this signer does; no secret is touched yet
  struct plan_t { std::vector<fcmp_msig_prepared_input> prepared; std::vector<carrot::RCTOutputEnoteProposal> enotes;
    carrot::encrypted_payment_id_t pid; bool have_pre; bool complete; };
  std::vector<plan_t> plans(set.txs.size());
  std::vector<crypto::hash> journal_ids;
  std::unordered_set<crypto::hash> unique_journal_ids;
  for (std::size_t k = 0; k < set.txs.size(); ++k)
  {
    wallet::fcmp_msig_tx &tx = set.txs[k];
    THROW_WALLET_EXCEPTION_IF(!tx.final_tx.empty(), error::wallet_internal_error, "Transaction is already fully signed");
    fcmp_multisig_verify_tx(tx, plans[k].prepared, plans[k].enotes, plans[k].pid);

    const std::vector<std::uint16_t> &S = tx.inputs.at(0).preprocess_signers;
    const std::vector<std::uint16_t> &H = tx.inputs.at(0).share_signers;
    for (const auto &in : tx.inputs)
    {
      THROW_WALLET_EXCEPTION_IF(in.preprocess_signers != S || in.share_signers != H ||
          in.preprocesses.size() != S.size() || in.shares.size() != H.size() || !in.sal_proof.empty(),
        error::wallet_internal_error, "FCMP++ multisig tx set: inconsistent signer data");
      for (const std::string &p : in.preprocesses)
        THROW_WALLET_EXCEPTION_IF(p.size() != FCMP_PP_MSIG_PREPROCESS_SIZE, error::wallet_internal_error,
          "FCMP++ multisig tx set: bad commitment size");
    }
    std::vector<std::uint16_t> sorted_S = S;
    std::sort(sorted_S.begin(), sorted_S.end());
    THROW_WALLET_EXCEPTION_IF(std::adjacent_find(sorted_S.begin(), sorted_S.end()) != sorted_S.end() ||
        S.empty() || S.size() > t || sorted_S.front() < 1 || sorted_S.back() > n, error::wallet_internal_error,
      "FCMP++ multisig tx set: bad signer set");
    for (const std::uint16_t h : H)
      THROW_WALLET_EXCEPTION_IF(!contains(S, h), error::wallet_internal_error, "FCMP++ multisig tx set: bad share signer");
    THROW_WALLET_EXCEPTION_IF(!H.empty() && S.size() != t, error::wallet_internal_error,
      "FCMP++ multisig tx set: shares before round 1 is complete");

    plans[k].have_pre = contains(S, me);
    if (!plans[k].have_pre)
    {
      THROW_WALLET_EXCEPTION_IF(S.size() >= t, error::wallet_internal_error,
        "Transaction already has commitments from enough signers; this signer is not part of the signing set");
      plans[k].complete = false;
    }
    else
    {
      THROW_WALLET_EXCEPTION_IF(contains(H, me), error::wallet_internal_error, "Transaction already signed by this signer");
      THROW_WALLET_EXCEPTION_IF(S.size() != t, error::wallet_internal_error,
        "Waiting for commitments from other signers: pass this tx set to another signer first");
      plans[k].complete = H.size() + 1 == t;
    }

    if (plans[k].have_pre)
    {
      for (const auto &in : tx.inputs)
      {
        const std::size_t pos = std::find(in.preprocess_signers.begin(), in.preprocess_signers.end(), me) -
          in.preprocess_signers.begin();
        const crypto::hash id = wallet::fcmp_safety::journal_entry_id(local_signer, tx.signable_tx_hash,
          in.onetime_address, in.preprocesses.at(pos));
        THROW_WALLET_EXCEPTION_IF(!unique_journal_ids.insert(id).second, error::wallet_internal_error,
          "FCMP++ multisig tx set: duplicate nonce journal id");
        journal_ids.push_back(id);
      }
    }
  }

  // Duplicate identities and journal ids have now been rejected, so nonce state may be updated.
  if (fcmp_multisig_expire_nonces())
    store();

  // anti-rollback layer 2: inputs whose stored nonce is about to be used must be unspent and not in the pool
  {
    std::vector<crypto::key_image> kis;
    for (std::size_t k = 0; k < set.txs.size(); ++k)
      if (plans[k].have_pre)
        for (const auto &in : set.txs[k].inputs)
          kis.push_back(in.key_image);
    fcmp_multisig_require_unspent_on_daemon(kis);
  }

  // pass 2: consume stored nonces. Order: (a) find, (b) refuse if the journal already records a use,
  // (c) journal the use and flush it, (d) erase from the cache and store, (e) only then compute.
  const std::vector<std::string> journal_paths = fcmp_multisig_journal_paths();
  std::vector<std::vector<nonce_seed_holder>> consumed(set.txs.size());
  std::vector<std::size_t> to_erase;
  std::unordered_set<std::size_t> unique_nonce_indices;
  for (std::size_t k = 0; k < set.txs.size(); ++k)
  {
    if (!plans[k].have_pre)
      continue;
    const wallet::fcmp_msig_tx &tx = set.txs[k];
    consumed[k] = std::vector<nonce_seed_holder>(tx.inputs.size());
    for (std::size_t i = 0; i < tx.inputs.size(); ++i)
    {
      const auto &in = tx.inputs[i];
      const std::size_t pos = std::find(in.preprocess_signers.begin(), in.preprocess_signers.end(), me) -
        in.preprocess_signers.begin();
      const std::string &my_pre = in.preprocesses.at(pos);
      auto it = std::find_if(m_fcmp_msig_state.nonces.begin(), m_fcmp_msig_state.nonces.end(),
        [&](const wallet::fcmp_msig_nonce_record &r){
          return r.signable_tx_hash == tx.signable_tx_hash && r.onetime_address == in.onetime_address &&
            r.preprocess == my_pre; });
      THROW_WALLET_EXCEPTION_IF(it == m_fcmp_msig_state.nonces.end(), error::wallet_internal_error,
        "The nonce this signer committed to for this transaction is not available (already used, or the wallet "
        "was restored): refusing to sign; create a new transfer");
      THROW_WALLET_EXCEPTION_IF(!it->usable_in_current_process, error::wallet_internal_error,
        "The nonce this signer committed to was loaded from wallet storage and cannot be used safely: "
        "refusing to sign; create a new transfer");
      const std::size_t nonce_index = std::distance(m_fcmp_msig_state.nonces.begin(), it);
      THROW_WALLET_EXCEPTION_IF(!unique_nonce_indices.insert(nonce_index).second, error::wallet_internal_error,
        "FCMP++ multisig tx set: duplicate nonce cache entry");
      consumed[k][i].seed = it->seed;
      to_erase.push_back(nonce_index);
    }
  }
  if (!journal_ids.empty())
  {
    std::string jerr;
    bool already_used = false;
    if (!wallet::fcmp_safety::journal_check_and_append(journal_paths, journal_ids, already_used, jerr))
    {
      for (auto &v : consumed) for (auto &h : v) memwipe(&h.seed, sizeof(h.seed));
      THROW_WALLET_EXCEPTION_IF(already_used, error::wallet_internal_error,
        "FCMP++ multisig: this nonce was already used according to the nonce journal (the wallet appears to have "
        "been restored from a backup); refusing to sign again. Create a new transfer");
      THROW_WALLET_EXCEPTION(error::wallet_internal_error, "FCMP++ multisig nonce journal: " + jerr + "; refusing to sign");
    }
    std::sort(to_erase.begin(), to_erase.end(), [](const auto &a, const auto &b){ return a > b; });
    for (const std::size_t nonce_index : to_erase)
    {
      auto &nonce = m_fcmp_msig_state.nonces.at(nonce_index);
      memwipe(&nonce.seed, sizeof(nonce.seed));
      m_fcmp_msig_state.nonces.erase(m_fcmp_msig_state.nonces.begin() + nonce_index);
    }
    store();
  }

  // pass 3: round 1 / round 2 / aggregation
  std::vector<wallet::fcmp_msig_nonce_record> new_nonces;
  const epee::scope_guard nonce_wiper([&]{ for (auto &r : new_nonces) memwipe(&r.seed, sizeof(r.seed)); });
  for (std::size_t k = 0; k < set.txs.size(); ++k)
  {
    wallet::fcmp_msig_tx &tx = set.txs[k];
    plan_t &plan = plans[k];
    const std::vector<std::uint16_t> S = tx.inputs.at(0).preprocess_signers;
    for (std::size_t i = 0; i < tx.inputs.size(); ++i)
    {
      wallet::fcmp_msig_input &in = tx.inputs[i];
      fcmp_msig_prepared_input &prep = plan.prepared[i];
      const epee::scope_guard prep_wiper([&]{ memwipe(&prep.offset, sizeof(prep.offset)); memwipe(&prep.y, sizeof(prep.y)); });
      multisig::fcmp::sal_session_params params{&keys, prep.offset, tx.signable_tx_hash, prep.rerandomized_output, prep.y};
      std::string error;

      std::vector<std::pair<std::uint16_t, std::string>> others;
      for (std::size_t j = 0; j < S.size(); ++j)
        if (S[j] != me)
          others.emplace_back(S[j], in.preprocesses[j]);

      if (!plan.have_pre)
      {
        nonce_seed_holder seed;
        std::string pre;
        THROW_WALLET_EXCEPTION_IF(!multisig::fcmp::sal_preprocess(params, pre, seed.seed, error),
          error::wallet_internal_error, "FCMP++ multisig preprocess failed: " + error);
        if (S.size() + 1 == t)
        {
          // last commitment: sign immediately, the nonce never leaves memory
          rct::key share;
          THROW_WALLET_EXCEPTION_IF(!multisig::fcmp::sal_sign(params, seed.seed, pre, others, share, error),
            error::wallet_internal_error, "FCMP++ multisig signing failed: " + error);
          in.preprocess_signers.push_back(me);
          in.preprocesses.push_back(pre);
          in.share_signers.push_back(me);
          in.shares.push_back(share);
        }
        else
        {
          wallet::fcmp_msig_nonce_record rec;
          rec.signable_tx_hash = tx.signable_tx_hash;
          rec.onetime_address = in.onetime_address;
          rec.preprocess = pre;
          rec.seed = seed.seed;
          rec.created_height = get_blockchain_current_height();
          rec.usable_in_current_process = true;
          new_nonces.push_back(rec);
          in.preprocess_signers.push_back(me);
          in.preprocesses.push_back(pre);
        }
        continue;
      }

      const std::size_t pos = std::find(S.begin(), S.end(), me) - S.begin();
      const std::string my_pre = in.preprocesses.at(pos);
      if (!plan.complete)
      {
        rct::key share;
        THROW_WALLET_EXCEPTION_IF(!multisig::fcmp::sal_sign(params, consumed[k][i].seed, my_pre, others, share, error),
          error::wallet_internal_error, "FCMP++ multisig signing failed: " + error);
        in.share_signers.push_back(me);
        in.shares.push_back(share);
        continue;
      }

      // aggregate: shares in the order of `others`
      std::vector<rct::key> shares;
      for (const auto &o : others)
      {
        const auto hit = std::find(in.share_signers.begin(), in.share_signers.end(), o.first);
        THROW_WALLET_EXCEPTION_IF(hit == in.share_signers.end(), error::wallet_internal_error,
          "FCMP++ multisig tx set: missing share");
        shares.push_back(in.shares.at(hit - in.share_signers.begin()));
      }
      fcmp_pp::FcmpPpSalProof proof;
      crypto::key_image L;
      std::uint16_t blamed = 0;
      if (!multisig::fcmp::sal_complete(params, consumed[k][i].seed, my_pre, others, shares, proof, L, blamed, error))
      {
        std::string who;
        if (blamed >= 1 && blamed <= sorted_signers.size())
          who = " (misbehaving signer: " + epee::string_tools::pod_to_hex(sorted_signers[blamed - 1]) + ")";
        THROW_WALLET_EXCEPTION(error::wallet_internal_error, "FCMP++ multisig aggregation failed: " + error + who);
      }
      THROW_WALLET_EXCEPTION_IF(L != in.key_image || L != m_transfers[prep.transfer_index].m_key_image,
        error::wallet_internal_error, "FCMP++ multisig: aggregated key image differs from the expected key image");
      in.sal_proof.assign(reinterpret_cast<const char*>(proof.data()), proof.size());
      // public fingerprints only (commitment and proof are public data): lets operators audit that a
      // commitment was never used for two different signatures
      MINFO("FCMP++ multisig: aggregated input " << in.onetime_address
        << " own_commitment=" << crypto::cn_fast_hash(my_pre.data(), my_pre.size())
        << " sal_proof=" << crypto::cn_fast_hash(in.sal_proof.data(), in.sal_proof.size()));
    }

    if (plan.complete)
    {
      std::vector<crypto::key_image> sorted_ki;
      std::vector<FcmpRerandomizedOutputCompressed> sorted_rerand;
      std::vector<fcmp_pp::OutputPair> sorted_pairs;
      std::vector<fcmp_pp::FcmpPpSalProof> sorted_proofs;
      for (std::size_t i = 0; i < tx.inputs.size(); ++i)
      {
        sorted_ki.push_back(tx.inputs[i].key_image);
        sorted_rerand.push_back(plan.prepared[i].rerandomized_output);
        sorted_pairs.push_back(carrot::to_output_pair(plan.prepared[i].hint));
        sorted_proofs.emplace_back(tx.inputs[i].sal_proof.begin(), tx.inputs[i].sal_proof.end());
      }
      const cryptonote::transaction ftx = wallet::finalize_fcmps_and_range_proofs(sorted_ki, sorted_rerand,
        sorted_pairs, sorted_proofs, plan.enotes, plan.pid, tx.proposal.fee, m_tree_cache, *m_curve_trees);
      THROW_WALLET_EXCEPTION_IF(rct::rct2hash(rct::get_pre_mlsag_hash(ftx.rct_signatures, hw::get_device("default"))) !=
          tx.signable_tx_hash, error::wallet_internal_error, "FCMP++ multisig: final tx hash mismatch");
      tx.final_tx = cryptonote::tx_to_blob(ftx);
      txids_out.push_back(cryptonote::get_transaction_hash(ftx));
      MINFO("FCMP++ multisig: completed tx " << txids_out.back());
    }
  }

  if (!new_nonces.empty())
  {
    for (auto &r : new_nonces)
      m_fcmp_msig_state.nonces.push_back(r);
    store();
  }
}
//----------------------------------------------------------------------------------------------------
std::vector<wallet2::pending_tx> wallet2::fcmp_multisig_completed_ptxs(const fcmp_msig_tx_set &set) const
{
  std::vector<pending_tx> ptxs;
  const auto k_view_dev = get_view_incoming_key_device();
  for (const wallet::fcmp_msig_tx &tx : set.txs)
  {
    THROW_WALLET_EXCEPTION_IF(tx.final_tx.empty(), error::wallet_internal_error,
      "FCMP++ multisig transaction is not fully signed yet");
    cryptonote::transaction ftx;
    THROW_WALLET_EXCEPTION_IF(!cryptonote::parse_and_validate_tx_from_blob(tx.final_tx, ftx),
      error::wallet_internal_error, "FCMP++ multisig: invalid final transaction");
    std::vector<crypto::key_image> sorted_ki;
    for (const auto &in : tx.inputs)
      sorted_ki.push_back(in.key_image);
    THROW_WALLET_EXCEPTION_IF(ftx.vin.size() != sorted_ki.size(), error::wallet_internal_error,
      "FCMP++ multisig: final transaction inputs mismatch");
    for (std::size_t i = 0; i < sorted_ki.size(); ++i)
    {
      const auto *in = boost::get<cryptonote::txin_to_key>(&ftx.vin[i]);
      THROW_WALLET_EXCEPTION_IF(!in || in->k_image != sorted_ki[i], error::wallet_internal_error,
        "FCMP++ multisig: final transaction key images mismatch");
    }
    pending_tx ptx = wallet::make_pending_carrot_tx(tx.proposal, sorted_ki, *k_view_dev);
    ptx.tx = ftx;
    ptx.selected_transfers = wallet::collect_selected_transfer_indices(ptx.construction_data, m_transfers);
    ptxs.push_back(std::move(ptx));
  }
  return ptxs;
}
//----------------------------------------------------------------------------------------------------
void wallet2::describe_fcmp_multisig_tx_set(const fcmp_msig_tx_set &set,
  std::vector<wallet::tx_reconstruct_variant_t> &constructions_out,
  std::vector<std::uint64_t> &weights_out) const
{
  for (const wallet::fcmp_msig_tx &tx : set.txs)
  {
    std::vector<fcmp_msig_prepared_input> prepared;
    std::vector<carrot::RCTOutputEnoteProposal> enotes;
    carrot::encrypted_payment_id_t pid;
    if (tx.final_tx.empty())
      fcmp_multisig_verify_tx(tx, prepared, enotes, pid); // throws on any mismatch
    for (auto &p : prepared)
    {
      memwipe(&p.offset, sizeof(p.offset));
      memwipe(&p.y, sizeof(p.y));
    }
    constructions_out.push_back(tx.proposal);
    std::uint64_t weight = 0;
    if (!tx.final_tx.empty())
    {
      cryptonote::transaction ftx;
      if (cryptonote::parse_and_validate_tx_from_blob(tx.final_tx, ftx))
        weight = cryptonote::get_transaction_weight(ftx);
    }
    weights_out.push_back(weight);
  }
}
//----------------------------------------------------------------------------------------------------
} //namespace tools
