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

// Post-quantum (experimental, testnet only) payments: the part of Blockchain that keeps
// the PQ pool in step with the chain. The rules themselves are in src/pq/.

#include "blockchain.h"

#include <cstring>
#include <string>

#include "blockchain_db/blockchain_db.h"
#include "cryptonote_basic/cryptonote_format_utils.h"
#include "misc_log_ex.h"
#include "ringct/rctOps.h"
#include "ringct/rctSigs.h"

#undef VEYLORAH_DEFAULT_LOG_CATEGORY
#define VEYLORAH_DEFAULT_LOG_CATEGORY "blockchain.pq"

namespace cryptonote
{
//------------------------------------------------------------------
namespace
{
  pq::network pq_net(network_type nettype)
  {
    return pq::network_from_node(static_cast<uint8_t>(nettype));
  }

  // The blob a PQ payment was parsed from: version byte, profile byte, frame.
  blobdata pq_payment_blob(const transaction_prefix &tx)
  {
    blobdata blob;
    blob.reserve(1 + tx.extra.size());
    blob.push_back(static_cast<char>(pq::PQ_TX_VERSION));
    blob.append(reinterpret_cast<const char *>(tx.extra.data()), tx.extra.size());
    return blob;
  }

  // The one output of a withdrawal. The frame's proof covers the descriptor (through
  // the context, checked by pq::parse_payment), so what is left to check is that the
  // descriptor describes an output this chain can hold and that is worth exactly what
  // leaves the pool for it:
  //   - the transaction object carries that output and nothing else;
  //   - the blinding factor is a canonical scalar and the commitment is
  //     blinding * G + amount * H for the public amount, so whoever spends the output
  //     later spends exactly that amount;
  //   - the one-time address and the commitment are valid points without torsion and
  //     the address is not the identity, as for every output from the FCMP++ fork on.
  bool pq_withdrawal_output_ok(const transaction &tx, const pq::payment &p)
  {
    if (p.withdrawal == nullptr || p.withdrawn == 0 || p.withdrawn > p.fee)
      return false;
    if (tx.vout.size() != 1 || tx.vout[0].amount != 0 || tx.vout[0].target.type() != typeid(txout_to_carrot_v1))
      return false;
    if (tx.rct_signatures.outPk.size() != 1 || tx.rct_signatures.ecdhInfo.size() != 1)
      return false;
    rct::key address, commitment, blinding;
    std::memcpy(address.bytes, p.withdrawal + pq::WITHDRAWAL_ADDRESS_AT, 32);
    std::memcpy(commitment.bytes, p.withdrawal + pq::WITHDRAWAL_COMMITMENT_AT, 32);
    std::memcpy(blinding.bytes, p.withdrawal + pq::WITHDRAWAL_BLINDING_AT, 32);
    // The object must show the same output the descriptor names.
    if (std::memcmp(&boost::get<txout_to_carrot_v1>(tx.vout[0].target).key, address.bytes, 32) != 0
        || !rct::equalKeys(tx.rct_signatures.outPk[0].mask, commitment))
      return false;
    if (sc_check(blinding.bytes) != 0)
      return false;
    if (!rct::equalKeys(rct::commit(p.withdrawn, blinding), commitment))
      return false;
    if (rct::equalKeys(address, rct::identity()))
      return false;
    return rct::verPointsForTorsion({address, commitment});
  }
}
//------------------------------------------------------------------
bool Blockchain::pq_active(uint8_t hf_version) const
{
  return m_pq_pool != nullptr && pq::is_active(pq_net(m_nettype), hf_version);
}
//------------------------------------------------------------------
bool Blockchain::get_pq_deposit_marker(const transaction_prefix &tx, pq::deposit &d)
{
  if (tx.version != 2 || tx.is_coinbase())
    return false;
  return pq::find_deposit(tx.extra, d);
}
//------------------------------------------------------------------
pq::verdict Blockchain::pq_parse_payment(const transaction_prefix &tx, uint8_t hf_version, pq::payment &p, blobdata &blob_storage) const
{
  // Network first: on mainnet and stagenet nothing else is looked at.
  const pq::network net = pq_net(m_nettype);
  if (!pq::network_permitted(net))
    return pq::verdict::NETWORK_FORBIDDEN;
  if (!tx.is_pq_payment())
    return pq::verdict::BAD_VERSION;
  blob_storage = pq_payment_blob(tx);
  return pq::parse_payment(net, hf_version, reinterpret_cast<const uint8_t *>(blob_storage.data()), blob_storage.size(), p);
}
//------------------------------------------------------------------
pq::verdict Blockchain::pq_check_tx(const transaction &tx, uint8_t hf_version, uint64_t &miner_fee) const
{
  CRITICAL_REGION_LOCAL(m_blockchain_lock);
  miner_fee = get_tx_fee(tx);

  if (tx.is_pq_payment())
  {
    if (!pq::network_permitted(pq_net(m_nettype)) || !m_pq_pool)
      return pq::verdict::NETWORK_FORBIDDEN;
    const blobdata blob = pq_payment_blob(tx);
    pq::payment p;
    // The cheap checks, the withdrawal's output among them, come before the proof.
    pq::verdict v = pq::parse_payment(pq_net(m_nettype), hf_version, reinterpret_cast<const uint8_t *>(blob.data()), blob.size(), p);
    if (v != pq::verdict::OK)
      return v;
    if (p.withdrawal != nullptr && !pq_withdrawal_output_ok(tx, p))
      return pq::verdict::BAD_WITHDRAWAL;
    if (p.withdrawal == nullptr && !tx.vout.empty())
      return pq::verdict::BAD_WITHDRAWAL;
    v = m_pq_pool->check_payment(hf_version, reinterpret_cast<const uint8_t *>(blob.data()), blob.size(), &p);
    if (v == pq::verdict::OK)
      miner_fee = p.miner_fee();
    return v;
  }

  pq::deposit d;
  if (!pq_active(hf_version) || !get_pq_deposit_marker(tx, d))
    return pq::verdict::OK;
  // A deposit is tried on a scratch block and taken back, so every rule add_deposit
  // enforces is enforced here too.
  if (m_pq_pool->in_block())
    return pq::verdict::NO_BLOCK;
  pq::verdict v = m_pq_pool->begin_block(hf_version);
  if (v != pq::verdict::OK)
    return v;
  if (d.amount == 0 || miner_fee < d.amount)
    v = pq::verdict::BAD_AMOUNT;
  else
    v = m_pq_pool->add_deposit(d.opening, d.amount);
  m_pq_pool->abort_block();
  if (v == pq::verdict::OK)
    miner_fee -= d.amount;
  return v;
}
//------------------------------------------------------------------
pq::verdict Blockchain::pq_apply_tx(const transaction &tx, uint8_t hf_version, uint64_t tx_fee, uint64_t &miner_fee)
{
  CRITICAL_REGION_LOCAL(m_blockchain_lock);
  miner_fee = tx_fee;

  if (tx.is_pq_payment())
  {
    if (!pq::network_permitted(pq_net(m_nettype)) || !m_pq_pool)
      return pq::verdict::NETWORK_FORBIDDEN;
    const blobdata blob = pq_payment_blob(tx);
    if (!m_pq_pool->in_block())
      return pq::verdict::NO_BLOCK;
    // A withdrawal's output is checked before anything is applied; add_payment parses
    // the same bytes again and verifies the proof.
    pq::payment p;
    pq::verdict v = pq::parse_payment(pq_net(m_nettype), hf_version, reinterpret_cast<const uint8_t *>(blob.data()), blob.size(), p);
    if (v != pq::verdict::OK)
      return v;
    if (p.withdrawal != nullptr && !pq_withdrawal_output_ok(tx, p))
      return pq::verdict::BAD_WITHDRAWAL;
    if (p.withdrawal == nullptr && !tx.vout.empty())
      return pq::verdict::BAD_WITHDRAWAL;
    uint64_t fee = 0, withdrawn = 0;
    v = m_pq_pool->add_payment(reinterpret_cast<const uint8_t *>(blob.data()), blob.size(), &fee, &withdrawn);
    if (v == pq::verdict::OK)
    {
      // Of what leaves the pool, the miner may claim only what is not paid out.
      CHECK_AND_ASSERT_THROW_MES(withdrawn == p.withdrawn && withdrawn <= fee, "PQ withdrawal changed between its two checks");
      miner_fee = fee - withdrawn;
    }
    return v;
  }

  pq::deposit d;
  if (!pq_active(hf_version) || !get_pq_deposit_marker(tx, d))
    return pq::verdict::OK;

  // The deposited amount is carried in the fee field. It must be covered by it; what is
  // left is the real fee, and only that may be claimed by the miner.
  const uint64_t declared_fee = tx.rct_signatures.txnFee;
  if (d.amount == 0 || declared_fee < d.amount)
    return pq::verdict::BAD_AMOUNT;
  const pq::verdict v = m_pq_pool->add_deposit(d.opening, d.amount);
  if (v == pq::verdict::OK)
    miner_fee = declared_fee - d.amount;
  return v;
}
//------------------------------------------------------------------
bool Blockchain::pq_begin_block(uint8_t hf_version)
{
  CRITICAL_REGION_LOCAL(m_blockchain_lock);
  if (!pq_active(hf_version))
    return false;
  const pq::verdict v = m_pq_pool->begin_block(hf_version);
  CHECK_AND_ASSERT_THROW_MES(v == pq::verdict::OK, "Cannot open a PQ block: " << pq::to_string(v));
  return true;
}
//------------------------------------------------------------------
void Blockchain::pq_abort_block()
{
  CRITICAL_REGION_LOCAL(m_blockchain_lock);
  if (m_pq_pool)
    m_pq_pool->abort_block();
}
//------------------------------------------------------------------
bool Blockchain::pq_end_block(uint64_t height)
{
  CHECK_AND_ASSERT_MES(m_pq_pool && m_pq_pool->in_block(), false, "No PQ block is open");
  const pq::verdict v = m_pq_pool->end_block();
  CHECK_AND_ASSERT_MES(v == pq::verdict::OK, false, "Cannot close the PQ block: " << pq::to_string(v));
  if (m_pq_pool->blocks() == 1)
    m_pq_first_height = height;
  if (height != m_pq_first_height + m_pq_pool->blocks() - 1)
  {
    MERROR("PQ pool is out of step with the chain at height " << height);
    m_pq_pool->pop_block();
    return false;
  }
  return true;
}
//------------------------------------------------------------------
void Blockchain::pq_on_block_popped(uint64_t popped_height)
{
  if (!m_pq_pool || m_pq_pool->blocks() == 0)
    return;
  if (popped_height != m_pq_first_height + m_pq_pool->blocks() - 1)
    return; // a block from before activation
  m_db->pq_remove_block_records_from(popped_height);
  if (!m_pq_pool->pop_block())
  {
    // Deeper than the undo records kept in memory: rebuild from the stored records.
    MWARNING("PQ pool: rebuilding after a deep reorganisation");
    CHECK_AND_ASSERT_THROW_MES(pq_load(), "Failed to rebuild the PQ pool");
  }
}
//------------------------------------------------------------------
bool Blockchain::pq_replay_block(uint64_t height)
{
  const block b = m_db->get_block_from_height(height);
  const uint8_t hf_version = b.major_version;
  if (!pq_active(hf_version))
    return true;
  if (m_pq_pool->begin_block(hf_version) != pq::verdict::OK)
    return false;
  for (const crypto::hash &txid : b.tx_hashes)
  {
    transaction tx;
    if (!m_db->get_tx(txid, tx) && !m_db->get_pruned_tx(txid, tx))
    {
      MERROR("PQ pool: transaction " << txid << " of block " << height << " is missing");
      m_pq_pool->abort_block();
      return false;
    }
    uint64_t miner_fee = 0;
    const pq::verdict v = pq_apply_tx(tx, hf_version, get_tx_fee(tx), miner_fee);
    if (v != pq::verdict::OK)
    {
      MERROR("PQ pool: transaction " << txid << " of block " << height << " does not replay: " << pq::to_string(v));
      m_pq_pool->abort_block();
      return false;
    }
  }
  if (!pq_end_block(height))
    return false;
  m_db->pq_put_block_record(height, m_pq_pool->last_block_record());
  return true;
}
//------------------------------------------------------------------
bool Blockchain::pq_load()
{
  const pq::network net = pq_net(m_nettype);
  const uint64_t chain_height = m_db->height();

  // 1. The stored records, in height order, as far as they are consistent.
  m_pq_pool = std::make_unique<pq::pool_state>(net);
  m_pq_first_height = 0;
  bool consistent = true;
  uint64_t next = 0;
  m_db->pq_for_all_block_records([&](uint64_t height, const blobdata_ref &record) {
    if (m_pq_pool->blocks() == 0)
      m_pq_first_height = height;
    else if (height != next)
      consistent = false;
    if (consistent && height >= chain_height)
      consistent = false;
    if (consistent && !pq_active(m_db->get_hard_fork_version(height)))
      consistent = false;
    if (consistent && height > 0 && m_pq_pool->blocks() == 0 && pq_active(m_db->get_hard_fork_version(height - 1)))
      consistent = false; // the first record must be the first PQ block
    if (consistent && !m_pq_pool->load_block_record(std::string(record.data(), record.size())))
      consistent = false;
    next = height + 1;
    return consistent;
  });

  if (!consistent)
  {
    MWARNING("PQ pool: stored records do not match the chain, rebuilding from the blocks");
    m_db->pq_remove_block_records_from(0);
    m_pq_pool = std::make_unique<pq::pool_state>(net);
    m_pq_first_height = 0;
  }

  // 2. Blocks the records do not cover yet: replay them. Proofs are verified again.
  uint64_t from = m_pq_pool->blocks() ? m_pq_first_height + m_pq_pool->blocks() : 0;
  if (m_pq_pool->blocks() == 0)
  {
    // Fork heights are fixed by the table, so the first PQ block is found by version.
    while (from < chain_height && !pq_active(m_db->get_hard_fork_version(from)))
      ++from;
  }
  for (uint64_t height = from; height < chain_height; ++height)
  {
    if (!pq_replay_block(height))
    {
      MERROR("PQ pool: cannot rebuild the pool at block " << height);
      return false;
    }
  }

  MINFO("PQ pool (experimental, testnet only): " << m_pq_pool->blocks() << " blocks, " << m_pq_pool->note_count()
    << " notes, balance " << print_money(m_pq_pool->balance()));
  return true;
}
//------------------------------------------------------------------
bool Blockchain::pq_init()
{
  m_pq_pool.reset();
  m_pq_first_height = 0;

  const pq::network net = pq_net(m_nettype);
  if (!pq::network_permitted(net))
    return true; // mainnet, stagenet: there is no pool and there never will be one

  if (m_db->is_read_only() || !m_db->pq_table_available())
  {
    MINFO("PQ pool not loaded: the database is read-only or cannot store it");
    return true;
  }

  CRITICAL_REGION_LOCAL(m_blockchain_lock);
  return pq_load();
}
//------------------------------------------------------------------
bool Blockchain::get_pq_info(pq_info &info) const
{
  CRITICAL_REGION_LOCAL(m_blockchain_lock);
  info = pq_info{};
  info.root = crypto::null_hash;
  const pq::network net = pq_net(m_nettype);
  info.permitted = pq::network_permitted(net) && m_pq_pool != nullptr;
  if (!info.permitted)
    return true;
  info.active = pq_active(get_current_hard_fork_version());
  info.activation_height = m_hardfork->get_earliest_ideal_height_for_version(pq::HF_VERSION_PQ_PAYMENT);
  info.blocks = m_pq_pool->blocks();
  info.notes = m_pq_pool->note_count();
  info.balance = m_pq_pool->balance();
  const pq::digest root = m_pq_pool->root();
  static_assert(sizeof(info.root.data) == sizeof(root), "root size");
  std::memcpy(info.root.data, root.data(), sizeof(info.root.data));
  return true;
}
//------------------------------------------------------------------
bool Blockchain::get_pq_blocks(uint64_t start_height, uint64_t max_blocks, std::vector<pq_block_entries> &blocks,
  uint64_t &first_height, uint64_t &pool_blocks, uint64_t &next_height, uint64_t &chain_height) const
{
  CRITICAL_REGION_LOCAL(m_blockchain_lock);
  blocks.clear();
  first_height = 0;
  pool_blocks = 0;
  chain_height = m_db->height();
  next_height = chain_height;
  if (!m_pq_pool || m_pq_pool->blocks() == 0)
    return true;

  db_rtxn_guard rtxn_guard(m_db);
  first_height = m_pq_first_height;
  pool_blocks = m_pq_pool->blocks();
  const uint64_t end = std::min(chain_height, first_height + pool_blocks);
  uint64_t height = std::max(start_height, first_height);
  for (uint64_t scanned = 0; height < end && scanned < max_blocks; ++height, ++scanned)
  {
    const block b = m_db->get_block_from_height(height);
    const uint8_t hf_version = b.major_version;
    if (!pq_active(hf_version))
      continue;
    pq_block_entries be;
    be.height = height;
    be.hash = get_block_hash(b);
    for (const crypto::hash &txid : b.tx_hashes)
    {
      transaction tx;
      if (!m_db->get_tx(txid, tx) && !m_db->get_pruned_tx(txid, tx))
      {
        MERROR("PQ pool: transaction " << txid << " of block " << height << " is missing");
        return false;
      }
      pq_entry e;
      e.txid = txid;
      e.deposit = false;
      e.fee = 0;
      e.withdrawn = 0;
      if (tx.is_pq_payment())
      {
        blobdata blob;
        pq::payment p;
        if (pq_parse_payment(tx, hf_version, p, blob) != pq::verdict::OK)
        {
          MERROR("PQ pool: payment " << txid << " of block " << height << " does not parse");
          return false;
        }
        e.notes.assign(p.outputs.begin(), p.outputs.end());
        e.tags.assign(p.tags.begin(), p.tags.end());
        e.fee = p.fee;
        e.withdrawn = p.withdrawn;
        e.magic.assign(reinterpret_cast<const char *>(p.frame), 16);
        static const size_t packet_at[2] = {208, 1396};
        static const size_t packet_len = 1188;
        for (size_t i = 0; i < 2; ++i)
          e.packets[i].assign(reinterpret_cast<const char *>(p.frame) + packet_at[i], packet_len);
      }
      else
      {
        pq::deposit d;
        if (!get_pq_deposit_marker(tx, d))
          continue;
        pq::digest leaf;
        if (!pq::note_leaf(d.opening, d.amount, leaf))
        {
          MERROR("PQ pool: deposit " << txid << " of block " << height << " has no leaf");
          return false;
        }
        e.deposit = true;
        e.notes.push_back(leaf);
        e.fee = d.amount; // for a deposit: the amount credited
      }
      be.entries.push_back(std::move(e));
    }
    if (!be.entries.empty())
      blocks.push_back(std::move(be));
  }
  next_height = height >= end ? chain_height : height;
  return true;
}
//------------------------------------------------------------------
}
