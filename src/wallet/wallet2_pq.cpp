// Copyright (c) 2026, The Veylorah Project
//
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without modification, are
// permitted provided that the following conditions are met:
//
// 1. Redistributions of source code must retain the above copyright notice, this list of
//    conditions and the following disclaimer.
//
// 2. Redistributions in binary form must reproduce the above copyright notice, this list
//    of conditions and the following disclaimer in the documentation and/or other
//    materials provided with the distribution.
//
// 3. Neither the name of the copyright holder nor the names of its contributors may be
//    used to endorse or promote products derived from this software without specific
//    prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY
// EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
// MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL
// THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
// PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT,
// STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF
// THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

// The wallet for post-quantum (experimental, testnet only) notes.
//
// Keys. Everything comes from one 32-byte seed that is drawn at random and kept in the
// keys file. It is NOT derived from the wallet's spend or view key: those can be computed
// from the wallet's public keys by the attacker this pool is meant for. The mnemonic seed
// of the wallet therefore does not restore PQ notes; the PQ seed has to be backed up on
// its own (pq_seed).
//
// State. There is none besides the seed and a counter. The wallet's notes are found again
// from the chain on every scan: deposits by trying the wallet's derived deposit nonces
// against the public openings, received notes by decrypting each payment's two packets
// and recomputing the commitment, spent notes by computing each note's tag and looking
// for it among the spent tags. The list of all leaves, which a proof needs, comes from the
// same scan and is checked against the root the daemon reports.

#include "wallet2.h"

#include <algorithm>
#include <map>
#include <set>

#include "carrot_core/destination.h"
#include "carrot_core/payment_proposal.h"
#include "crypto/crypto.h"
#include "cryptonote_basic/cryptonote_format_utils.h"
#include "pq/pq_payment.h"
#include "pq/pq_rust/veylorah_pq_wallet.h"
#include "ringct/rctOps.h"
#include "rpc/core_rpc_server_commands_defs.h"
#include "string_tools.h"

#undef VEYLORAH_DEFAULT_LOG_CATEGORY
#define VEYLORAH_DEFAULT_LOG_CATEGORY "wallet.wallet2.pq"

namespace tools
{
namespace
{
  using pq_digest = std::array<uint8_t, 32>;

  // How many deposit counters past the last one seen are tried when looking for deposits.
  constexpr uint64_t PQ_DEPOSIT_LOOKAHEAD = 50;
  const char *const PQ_DEPOSIT_COUNTER_ATTRIBUTE = "pq.deposit_counter";

  bool hex_to_bytes(const std::string &hex, uint8_t *out, size_t len)
  {
    std::string bin;
    if (hex.size() != 2 * len || !epee::string_tools::parse_hexstr_to_binbuff(hex, bin) || bin.size() != len)
      return false;
    memcpy(out, bin.data(), len);
    return true;
  }

  std::string bytes_to_hex(const uint8_t *data, size_t len)
  {
    return epee::string_tools::buff_to_hex_nodelimer(std::string(reinterpret_cast<const char *>(data), len));
  }

  const char *wallet_error_text(int32_t code)
  {
    switch (code)
    {
      case VEY_PQ_WALLET_BALANCE: return "the amounts do not balance, or the payment is zero";
      case VEY_PQ_WALLET_NOTE: return "a note to spend is not in the note tree where the wallet expects it";
      case VEY_PQ_WALLET_ADDRESS: return "the recipient's PQ address is malformed";
      case VEY_PQ_WALLET_OVERSIZE: return "the proof does not fit the frame";
      case VEY_PQ_WALLET_PROVE: return "proving failed";
      default: return "internal failure";
    }
  }
}
//----------------------------------------------------------------------------------------------------
pq::network wallet2::pq_require_network()
{
  const pq::network net = pq::network_from_node(static_cast<uint8_t>(m_nettype));
  THROW_WALLET_EXCEPTION_IF(!pq::network_permitted(net), error::wallet_internal_error,
    "Post-quantum payments (experimental) do not exist on this network");
  // On mainnet every PQ function waits for the fork: no keys, deposits, scans or
  // payments before the daemon's chain has reached the PQ activation height.
  if (net == pq::network::MAINNET)
  {
    bool active = false;
    try { active = use_fork_rules(pq::HF_VERSION_PQ_PAYMENT, 0); }
    catch (...) { active = false; }
    THROW_WALLET_EXCEPTION_IF(!active, error::wallet_internal_error,
      "Post-quantum payments (experimental) are not active on mainnet yet: they start at block "
      + std::to_string(pq::MAINNET_PQ_ACTIVATION_HEIGHT) + " (needs a connected, synchronised daemon)");
  }
  return net;
}
//----------------------------------------------------------------------------------------------------
bool wallet2::pq_has_keys() const
{
  return m_pq_seed_set;
}
//----------------------------------------------------------------------------------------------------
void wallet2::pq_create_keys()
{
  pq_require_network();
  THROW_WALLET_EXCEPTION_IF(m_pq_seed_set, error::wallet_internal_error, "This wallet already has post-quantum keys");
  THROW_WALLET_EXCEPTION_IF(m_multisig || watch_only(), error::wallet_internal_error,
    "Post-quantum notes need a full, single-signer wallet");
  // From the operating system, and from nothing else: see the top of this file.
  crypto::generate_random_bytes_thread_safe(m_pq_seed.size(), m_pq_seed.data());
  m_pq_seed_set = true;
}
//----------------------------------------------------------------------------------------------------
std::string wallet2::pq_seed() const
{
  THROW_WALLET_EXCEPTION_IF(!m_pq_seed_set, error::wallet_internal_error, "This wallet has no post-quantum keys yet");
  return bytes_to_hex(m_pq_seed.data(), m_pq_seed.size());
}
//----------------------------------------------------------------------------------------------------
void wallet2::pq_restore_keys(const std::string &seed_hex)
{
  pq_require_network();
  THROW_WALLET_EXCEPTION_IF(m_pq_seed_set, error::wallet_internal_error, "This wallet already has post-quantum keys");
  THROW_WALLET_EXCEPTION_IF(!hex_to_bytes(seed_hex, m_pq_seed.data(), m_pq_seed.size()), error::wallet_internal_error,
    "A post-quantum seed is 64 hex characters");
  m_pq_seed_set = true;
}
//----------------------------------------------------------------------------------------------------
std::string wallet2::pq_address() const
{
  THROW_WALLET_EXCEPTION_IF(!m_pq_seed_set, error::wallet_internal_error, "This wallet has no post-quantum keys yet");
  std::vector<uint8_t> address(VEY_PQ_ADDRESS_LEN);
  THROW_WALLET_EXCEPTION_IF(vey_pq_wallet_address(m_pq_seed.data(), address.data()) != VEY_PQ_OK, error::wallet_internal_error,
    "Cannot derive the post-quantum address");
  return bytes_to_hex(address.data(), address.size());
}
//----------------------------------------------------------------------------------------------------
wallet2::pq_state wallet2::pq_scan()
{
  pq_require_network();
  THROW_WALLET_EXCEPTION_IF(!m_pq_seed_set, error::wallet_internal_error, "This wallet has no post-quantum keys yet");

  uint64_t stored_counter = 0;
  {
    std::string value;
    if (get_attribute(PQ_DEPOSIT_COUNTER_ATTRIBUTE, value))
      stored_counter = strtoull(value.c_str(), nullptr, 10);
  }

  // The chain can move while it is read. Two attempts; the second one usually sees it still.
  for (int attempt = 0; attempt < 3; ++attempt)
  {
    pq_state state{};
    std::set<pq_digest> spent_tags;
    std::map<pq_digest, uint64_t> own_openings; // leaf-independent: opening -> counter
    uint64_t counters_made = 0;
    const auto extend_openings = [&](uint64_t upto)
    {
      for (; counters_made < upto; ++counters_made)
      {
        pq_digest nonce, opening;
        THROW_WALLET_EXCEPTION_IF(vey_pq_wallet_deposit(m_pq_seed.data(), counters_made, nonce.data(), opening.data()) != VEY_PQ_OK,
          error::wallet_internal_error, "Cannot derive a deposit opening");
        own_openings.emplace(opening, counters_made);
      }
    };
    extend_openings(stored_counter + PQ_DEPOSIT_LOOKAHEAD);

    uint64_t next = 0, chain_height = 0;
    bool done = false;
    while (!done)
    {
      cryptonote::COMMAND_RPC_GET_PQ_BLOCKS::request req = AUTO_VAL_INIT(req);
      cryptonote::COMMAND_RPC_GET_PQ_BLOCKS::response res = AUTO_VAL_INIT(res);
      req.start_height = next;
      req.count = 1000;
      {
        const boost::lock_guard<boost::recursive_mutex> lock{m_daemon_rpc_mutex};
        const bool r = epee::net_utils::invoke_http_json_rpc("/json_rpc", "get_pq_blocks", req, res, *m_http_client, rpc_timeout);
        THROW_WALLET_EXCEPTION_IF(!r || res.status != CORE_RPC_STATUS_OK, error::wallet_internal_error,
          "The daemon did not return the post-quantum pool history");
      }
      chain_height = res.height;
      for (const auto &block : res.blocks)
      {
        for (const auto &entry : block.entries)
        {
          crypto::hash txid = crypto::null_hash;
          epee::string_tools::hex_to_pod(entry.txid, txid);
          std::vector<pq_digest> notes(entry.notes.size());
          for (size_t i = 0; i < notes.size(); ++i)
            THROW_WALLET_EXCEPTION_IF(!hex_to_bytes(entry.notes[i], notes[i].data(), 32), error::wallet_internal_error,
              "Malformed note in the daemon's answer");
          for (const std::string &tag_hex : entry.tags)
          {
            pq_digest tag;
            THROW_WALLET_EXCEPTION_IF(!hex_to_bytes(tag_hex, tag.data(), 32), error::wallet_internal_error,
              "Malformed tag in the daemon's answer");
            spent_tags.insert(tag);
          }

          if (entry.deposit)
          {
            // Ours if its leaf is the leaf of one of our openings with the public amount.
            // The daemon gives the leaf, not the opening, so each candidate is recomputed.
            THROW_WALLET_EXCEPTION_IF(notes.size() != 1, error::wallet_internal_error, "Malformed deposit in the daemon's answer");
            for (const auto &candidate : own_openings)
            {
              pq_digest leaf;
              if (!pq::note_leaf(candidate.first, entry.amount, leaf) || leaf != notes[0])
                continue;
              pq_note note{};
              note.index = state.leaves.size();
              note.leaf = notes[0];
              pq_digest opening;
              vey_pq_wallet_deposit(m_pq_seed.data(), candidate.second, note.nonce.data(), opening.data());
              note.amount = entry.amount;
              note.deposit = true;
              note.txid = txid;
              note.height = block.height;
              state.notes.push_back(note);
              state.next_deposit = std::max(state.next_deposit, candidate.second + 1);
              extend_openings(candidate.second + 1 + PQ_DEPOSIT_LOOKAHEAD);
              break;
            }
          }
          else
          {
            THROW_WALLET_EXCEPTION_IF(notes.size() != 2 || entry.packets.size() != 2, error::wallet_internal_error,
              "Malformed payment in the daemon's answer");
            uint8_t magic[16];
            THROW_WALLET_EXCEPTION_IF(!hex_to_bytes(entry.magic, magic, sizeof(magic)), error::wallet_internal_error,
              "Malformed payment in the daemon's answer");
            for (size_t i = 0; i < 2; ++i)
            {
              std::vector<uint8_t> packet(VEY_PQ_PACKET_LEN);
              THROW_WALLET_EXCEPTION_IF(!hex_to_bytes(entry.packets[i], packet.data(), packet.size()), error::wallet_internal_error,
                "Malformed packet in the daemon's answer");
              // Decrypt, recompute the commitment, and only then credit: the function
              // succeeds only if the note inside the packet is the note committed to.
              pq_note note{};
              if (vey_pq_wallet_receive(m_pq_seed.data(), magic, packet.data(), notes[i].data(), note.nonce.data(), &note.amount) != VEY_PQ_OK)
                continue;
              note.index = state.leaves.size() + i;
              note.leaf = notes[i];
              note.deposit = false;
              note.txid = txid;
              note.height = block.height;
              state.notes.push_back(note);
            }
          }
          state.leaves.insert(state.leaves.end(), notes.begin(), notes.end());
        }
      }
      done = res.pool_blocks == 0 || res.next_height >= res.height;
      next = res.next_height;
    }

    for (pq_note &note : state.notes)
    {
      pq_digest tag;
      THROW_WALLET_EXCEPTION_IF(vey_pq_wallet_tag(m_pq_seed.data(), note.leaf.data(), tag.data()) != VEY_PQ_OK,
        error::wallet_internal_error, "Cannot compute a note's tag");
      note.spent = spent_tags.count(tag) != 0;
      if (!note.spent)
        state.balance += note.amount;
    }
    state.height = chain_height;
    state.next_deposit = std::max(state.next_deposit, stored_counter);

    // The leaves must be the tree the chain has now, or a proof made from them is void.
    cryptonote::COMMAND_RPC_GET_PQ_INFO::request ireq = AUTO_VAL_INIT(ireq);
    cryptonote::COMMAND_RPC_GET_PQ_INFO::response ires = AUTO_VAL_INIT(ires);
    {
      const boost::lock_guard<boost::recursive_mutex> lock{m_daemon_rpc_mutex};
      const bool r = epee::net_utils::invoke_http_json_rpc("/json_rpc", "get_pq_info", ireq, ires, *m_http_client, rpc_timeout);
      THROW_WALLET_EXCEPTION_IF(!r || ires.status != CORE_RPC_STATUS_OK, error::wallet_internal_error,
        "The daemon did not return the post-quantum pool state");
    }
    THROW_WALLET_EXCEPTION_IF(!ires.permitted, error::wallet_internal_error,
      "The daemon has no post-quantum pool (wrong network?)");
    state.active = ires.active;
    state.pool_balance = ires.balance;
    THROW_WALLET_EXCEPTION_IF(vey_pq_wallet_root(state.leaves.empty() ? nullptr : state.leaves[0].data(), state.leaves.size(), state.root.data()) != VEY_PQ_OK,
      error::wallet_internal_error, "Cannot compute the note-tree root");
    if (ires.notes == state.leaves.size() && ires.root == bytes_to_hex(state.root.data(), 32))
      return state;
    MWARNING("PQ scan: the chain moved during the scan, scanning again");
  }
  THROW_WALLET_EXCEPTION(error::wallet_internal_error, "The note tree read from the daemon does not match the root it reports");
}
//----------------------------------------------------------------------------------------------------
std::vector<wallet2::pending_tx> wallet2::create_pq_deposit_to_self(uint64_t amount, fee_priority priority, uint32_t subaddr_account)
{
  pq_require_network();
  THROW_WALLET_EXCEPTION_IF(!m_pq_seed_set, error::wallet_internal_error, "This wallet has no post-quantum keys yet");
  // A counter is used once: the same counter and amount would be the same note, which the
  // chain refuses. The scan knows the counters the chain has seen; the attribute covers
  // deposits that are still on their way.
  const pq_state state = pq_scan();
  const uint64_t counter = state.next_deposit;
  pq_digest nonce, opening;
  THROW_WALLET_EXCEPTION_IF(vey_pq_wallet_deposit(m_pq_seed.data(), counter, nonce.data(), opening.data()) != VEY_PQ_OK,
    error::wallet_internal_error, "Cannot derive a deposit opening");
  std::vector<pending_tx> ptx = create_pq_deposit_transaction(amount, opening, priority, subaddr_account);
  set_attribute(PQ_DEPOSIT_COUNTER_ATTRIBUTE, std::to_string(counter + 1));
  return ptx;
}
//----------------------------------------------------------------------------------------------------
uint64_t wallet2::pq_payment_fee(bool withdrawal)
{
  const uint64_t size = pq::TX_PREFIX_LEN + pq::FRAME_LEN_A8 + (withdrawal ? pq::WITHDRAWAL_LEN : 0);
  const uint64_t per_byte = get_base_fee(fee_priority::Normal);
  const uint64_t mask = std::max<uint64_t>(1, get_fee_quantization_mask());
  const uint64_t fee = size * per_byte;
  return (fee + mask - 1) / mask * mask;
}
//----------------------------------------------------------------------------------------------------
crypto::hash wallet2::pq_build_and_send(const pq_state &state, const std::string &recipient_hex, uint64_t pay, uint64_t out_of_pool,
  const std::function<std::vector<uint8_t>(const std::array<uint8_t, 32> &first_tag)> &make_descriptor, pq_sent *sent)
{
  const pq::network net = pq_require_network();
  THROW_WALLET_EXCEPTION_IF(!state.active, error::wallet_internal_error, "Post-quantum payments are not active on this chain yet");
  THROW_WALLET_EXCEPTION_IF(pay == 0, error::wallet_internal_error, "The amount is zero");
  THROW_WALLET_EXCEPTION_IF(out_of_pool > state.pool_balance, error::wallet_internal_error,
    "The pool's public balance does not cover the fee");

  std::vector<uint8_t> recipient(VEY_PQ_ADDRESS_LEN);
  THROW_WALLET_EXCEPTION_IF(!hex_to_bytes(recipient_hex, recipient.data(), recipient.size()), error::wallet_internal_error,
    "A post-quantum address is " + std::to_string(2 * VEY_PQ_ADDRESS_LEN) + " hex characters");

  // Inputs: at most two notes. The largest unspent note alone if it is enough, otherwise
  // the two largest. More than two notes cannot be spent at once.
  THROW_WALLET_EXCEPTION_IF(pay > std::numeric_limits<uint64_t>::max() - out_of_pool, error::wallet_internal_error, "The amount is too large");
  const uint64_t needed = pay + out_of_pool;
  std::vector<pq_note> unspent;
  for (const pq_note &n : state.notes)
    if (!n.spent && n.amount != 0)
      unspent.push_back(n);
  std::sort(unspent.begin(), unspent.end(), [](const pq_note &a, const pq_note &b) { return a.amount > b.amount; });
  THROW_WALLET_EXCEPTION_IF(unspent.empty(), error::wallet_internal_error, "No unspent post-quantum notes");
  std::vector<vey_pq_input> inputs;
  uint64_t in_total = 0;
  for (size_t i = 0; i < unspent.size() && i < 2 && in_total < needed; ++i)
  {
    vey_pq_input in{};
    in.index = unspent[i].index;
    in.amount = unspent[i].amount;
    memcpy(in.nonce, unspent[i].nonce.data(), 32);
    inputs.push_back(in);
    in_total += unspent[i].amount;
  }
  THROW_WALLET_EXCEPTION_IF(in_total < needed, error::wallet_internal_error,
    "Not enough in the two largest post-quantum notes: " + cryptonote::print_money(in_total) + " available to one payment, "
    + cryptonote::print_money(needed) + " needed. Send to yourself first to join notes.");
  const uint64_t change = in_total - needed;

  // The context: random for a plain payment, the name of the descriptor for a withdrawal.
  std::vector<uint8_t> descriptor;
  std::array<uint8_t, pq::CONTEXT_LEN> context;
  if (make_descriptor)
  {
    pq_digest first_tag;
    const pq_note *first = nullptr;
    for (const pq_note &n : state.notes)
      if (n.index == inputs[0].index)
        first = &n;
    THROW_WALLET_EXCEPTION_IF(first == nullptr || vey_pq_wallet_tag(m_pq_seed.data(), first->leaf.data(), first_tag.data()) != VEY_PQ_OK,
      error::wallet_internal_error, "Cannot compute the first tag");
    descriptor = make_descriptor(first_tag);
    THROW_WALLET_EXCEPTION_IF(descriptor.size() != pq::WITHDRAWAL_LEN || !pq::withdrawal_context(net, pq::PROFILE_A8, descriptor.data(), context),
      error::wallet_internal_error, "Cannot build the withdrawal descriptor");
  }
  else
  {
    crypto::generate_random_bytes_thread_safe(context.size(), context.data());
    while (context[0] == pq::CONTEXT_WITHDRAWAL)
      crypto::generate_random_bytes_thread_safe(1, context.data());
  }

  std::vector<uint8_t> blob(pq::TX_PREFIX_LEN + pq::FRAME_LEN_A8);
  blob[0] = pq::PQ_TX_VERSION;
  blob[1] = pq::PROFILE_A8;
  const auto started = std::chrono::steady_clock::now();
  const int32_t rc = vey_pq_wallet_pay(pq::PROFILE_A8, reinterpret_cast<const uint8_t *>(pq::network_tag(net)), m_pq_seed.data(),
    state.leaves[0].data(), state.leaves.size(), inputs.data(), inputs.size(), recipient.data(), pay, change, out_of_pool,
    context.data(), blob.data() + pq::TX_PREFIX_LEN, pq::FRAME_LEN_A8);
  const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
  THROW_WALLET_EXCEPTION_IF(rc != VEY_PQ_OK, error::wallet_internal_error,
    std::string("Could not build the post-quantum payment: ") + wallet_error_text(rc));
  blob.insert(blob.end(), descriptor.begin(), descriptor.end());

  // What is sent must be what the node will read.
  cryptonote::transaction tx;
  THROW_WALLET_EXCEPTION_IF(!cryptonote::parse_and_validate_tx_from_blob(std::string(reinterpret_cast<const char *>(blob.data()), blob.size()), tx),
    error::wallet_internal_error, "The post-quantum payment does not parse");
  const crypto::hash txid = cryptonote::get_transaction_hash(tx);

  cryptonote::COMMAND_RPC_SEND_RAW_TX::request req = AUTO_VAL_INIT(req);
  cryptonote::COMMAND_RPC_SEND_RAW_TX::response res = AUTO_VAL_INIT(res);
  req.tx_as_hex = bytes_to_hex(blob.data(), blob.size());
  req.do_not_relay = false;
  req.do_sanity_checks = false;
  {
    const boost::lock_guard<boost::recursive_mutex> lock{m_daemon_rpc_mutex};
    const bool r = epee::net_utils::invoke_http_json("/sendrawtransaction", req, res, *m_http_client, rpc_timeout);
    THROW_WALLET_EXCEPTION_IF(!r || res.status != CORE_RPC_STATUS_OK, error::wallet_internal_error,
      "The daemon refused the post-quantum payment: " + (res.reason.empty() ? res.status : res.reason));
  }

  if (sent)
  {
    sent->txid = txid;
    sent->inputs = inputs.size();
    sent->change = change;
    sent->fee = out_of_pool;
    sent->proving_seconds = seconds;
  }
  return txid;
}
//----------------------------------------------------------------------------------------------------
crypto::hash wallet2::pq_send(const std::string &recipient_hex, uint64_t amount, uint64_t fee, pq_sent *sent)
{
  THROW_WALLET_EXCEPTION_IF(!m_pq_seed_set, error::wallet_internal_error, "This wallet has no post-quantum keys yet");
  const pq_state state = pq_scan();
  if (fee == 0)
    fee = pq_payment_fee(false);
  return pq_build_and_send(state, recipient_hex, amount, fee, nullptr, sent);
}
//----------------------------------------------------------------------------------------------------
crypto::hash wallet2::pq_withdraw(uint64_t amount, const cryptonote::account_public_address &destination, bool is_subaddress, uint64_t fee, pq_sent *sent)
{
  THROW_WALLET_EXCEPTION_IF(!m_pq_seed_set, error::wallet_internal_error, "This wallet has no post-quantum keys yet");
  THROW_WALLET_EXCEPTION_IF(amount == 0, error::wallet_internal_error, "The amount is zero");
  const pq_state state = pq_scan();
  if (fee == 0)
    fee = pq_payment_fee(true);
  THROW_WALLET_EXCEPTION_IF(amount > std::numeric_limits<uint64_t>::max() - fee, error::wallet_internal_error, "The amount is too large");

  // The transparent output: an ordinary Carrot output to the destination, worth `amount`,
  // whose input context is built from the payment's first spent tag where an ordinary
  // transaction uses its first key image. The amount is public, so the blinding factor of
  // its commitment is published: the chain checks that the commitment opens to the amount.
  const auto make_descriptor = [&](const pq_digest &first_tag)
  {
    carrot::CarrotPaymentProposalV1 proposal;
    proposal.destination.address_spend_pubkey = destination.m_spend_public_key;
    proposal.destination.address_view_pubkey = destination.m_view_public_key;
    proposal.destination.is_subaddress = is_subaddress;
    proposal.destination.payment_id = carrot::null_payment_id;
    proposal.amount = amount;
    proposal.randomness = carrot::gen_janus_anchor();

    crypto::key_image context_image;
    static_assert(sizeof(context_image) == 32, "key image size");
    memcpy(&context_image, first_tag.data(), 32);

    carrot::RCTOutputEnoteProposal out;
    carrot::encrypted_payment_id_t unused_pid;
    carrot::get_output_proposal_normal_v1(proposal, context_image, out, unused_pid);

    std::vector<uint8_t> d(pq::WITHDRAWAL_LEN, 0);
    for (size_t i = 0; i < 8; ++i)
      d[pq::WITHDRAWAL_AMOUNT_AT + i] = uint8_t(amount >> (8 * i));
    memcpy(&d[pq::WITHDRAWAL_ADDRESS_AT], &out.enote.onetime_address, 32);
    memcpy(&d[pq::WITHDRAWAL_COMMITMENT_AT], &out.enote.amount_commitment, 32);
    memcpy(&d[pq::WITHDRAWAL_BLINDING_AT], &out.amount_blinding_factor, 32);
    memcpy(&d[pq::WITHDRAWAL_ENC_AMOUNT_AT], &out.enote.amount_enc, 8);
    memcpy(&d[pq::WITHDRAWAL_VIEW_TAG_AT], &out.enote.view_tag, 3);
    memcpy(&d[pq::WITHDRAWAL_ANCHOR_AT], &out.enote.anchor_enc, 16);
    memcpy(&d[pq::WITHDRAWAL_EPHEMERAL_AT], &out.enote.enote_ephemeral_pubkey, 32);
    return d;
  };

  // The proof needs a payment that is not zero: one atomic unit goes back to the wallet
  // as a note, next to the change.
  const uint64_t keep = 1;
  return pq_build_and_send(state, pq_address(), keep, amount + fee, make_descriptor, sent);
}
//----------------------------------------------------------------------------------------------------
}
