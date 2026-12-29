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

// Post-quantum (experimental, testnet only) withdrawals: value leaving the PQ pool for a
// transparent output.
//
// The frames are made here with the wallet's prover, because a withdrawal's proof names
// its descriptor and no saved lab frame does. Two proofs are made, once, and shared by the
// tests: one withdrawal that is right, and one whose output commitment does not open to
// the amount it claims.

#include <array>
#include <cstring>
#include <string>
#include <vector>

#include <boost/filesystem.hpp>

#include "gtest/gtest.h"

#include "blockchain_db/blockchain_db.h"
#include "crypto/hash.h"
#include "cryptonote_basic/cryptonote_basic.h"
#include "cryptonote_basic/cryptonote_format_utils.h"
#include "cryptonote_core/blockchain.h"
#include "cryptonote_core/blockchain_and_pool.h"
#include "cryptonote_core/cryptonote_core.h"
#include "pq/pq_payment.h"
#include "pq/pq_pool.h"
#include "pq/pq_rust/veylorah_pq_wallet.h"
#include "pq/pq_tx.h"
#include "ringct/rctOps.h"
#include "wallet/scanning_tools.h"

namespace
{
  using cryptonote::blobdata;
  using cryptonote::transaction;

  constexpr uint64_t DEPOSIT = 5000000000000ULL;
  constexpr uint64_t AMOUNT = 3000000000000ULL;   // paid out
  constexpr uint64_t MINER_FEE = 400000000000ULL; // the rest of the public fee
  constexpr uint64_t KEEP = 1;                    // the payment note the proof insists on
  constexpr uint8_t HF = pq::HF_VERSION_PQ_PAYMENT;
  const uint8_t *const NET = reinterpret_cast<const uint8_t *>("SYNTH001");

  struct made
  {
    std::array<uint8_t, 32> seed;
    pq::digest nonce, opening, leaf, tag;
    std::vector<uint8_t> descriptor;
    rct::key address, commitment, blinding;
    blobdata blob; // 03 | 08 | frame | descriptor
    bool ok = false;
  };

  made make(bool commitment_opens)
  {
    made m;
    m.seed.fill(commitment_opens ? 0x11 : 0x12);
    if (vey_pq_wallet_deposit(m.seed.data(), 0, m.nonce.data(), m.opening.data()) != VEY_PQ_OK)
      return m;
    if (!pq::note_leaf(m.opening, DEPOSIT, m.leaf))
      return m;
    if (vey_pq_wallet_tag(m.seed.data(), m.leaf.data(), m.tag.data()) != VEY_PQ_OK)
      return m;

    m.address = rct::scalarmultBase(rct::skGen());
    m.blinding = rct::skGen();
    m.commitment = rct::commit(commitment_opens ? AMOUNT : AMOUNT + 1, m.blinding);
    m.descriptor.assign(pq::WITHDRAWAL_LEN, 0);
    for (size_t i = 0; i < 8; ++i)
      m.descriptor[pq::WITHDRAWAL_AMOUNT_AT + i] = uint8_t(AMOUNT >> (8 * i));
    memcpy(&m.descriptor[pq::WITHDRAWAL_ADDRESS_AT], m.address.bytes, 32);
    memcpy(&m.descriptor[pq::WITHDRAWAL_COMMITMENT_AT], m.commitment.bytes, 32);
    memcpy(&m.descriptor[pq::WITHDRAWAL_BLINDING_AT], m.blinding.bytes, 32);
    for (size_t i = pq::WITHDRAWAL_ENC_AMOUNT_AT; i < pq::WITHDRAWAL_LEN; ++i)
      m.descriptor[i] = uint8_t(0xA0 + i);

    std::array<uint8_t, pq::CONTEXT_LEN> context;
    if (!pq::withdrawal_context(pq::network::FAKECHAIN, pq::PROFILE_A8, m.descriptor.data(), context))
      return m;

    std::vector<uint8_t> own(VEY_PQ_ADDRESS_LEN);
    if (vey_pq_wallet_address(m.seed.data(), own.data()) != VEY_PQ_OK)
      return m;
    vey_pq_input in{};
    in.index = 0;
    in.amount = DEPOSIT;
    memcpy(in.nonce, m.nonce.data(), 32);
    std::vector<uint8_t> frame(pq::FRAME_LEN_A8);
    if (vey_pq_wallet_pay(pq::PROFILE_A8, NET, m.seed.data(), m.leaf.data(), 1, &in, 1, own.data(),
          KEEP, DEPOSIT - KEEP - AMOUNT - MINER_FEE, AMOUNT + MINER_FEE, context.data(), frame.data(), frame.size()) != VEY_PQ_OK)
      return m;

    m.blob.push_back(char(pq::PQ_TX_VERSION));
    m.blob.push_back(char(pq::PROFILE_A8));
    m.blob.append(reinterpret_cast<const char *>(frame.data()), frame.size());
    m.blob.append(reinterpret_cast<const char *>(m.descriptor.data()), m.descriptor.size());
    m.ok = true;
    return m;
  }

  const made &good()
  {
    static const made m = make(true);
    return m;
  }
  const made &bad_commitment()
  {
    static const made m = make(false);
    return m;
  }

  const uint8_t *bytes(const blobdata &b) { return reinterpret_cast<const uint8_t *>(b.data()); }

  // A pool whose only note is the fixture's deposit, with a block open after it.
  struct funded_pool
  {
    pq::pool_state pool{pq::network::FAKECHAIN};
    explicit funded_pool(const made &m)
    {
      EXPECT_EQ(pool.begin_block(HF), pq::verdict::OK);
      EXPECT_EQ(pool.add_deposit(m.opening, DEPOSIT), pq::verdict::OK);
      EXPECT_EQ(pool.end_block(), pq::verdict::OK);
      EXPECT_EQ(pool.begin_block(HF), pq::verdict::OK);
    }
  };

  struct open_gate
  {
    open_gate() { pq::enable_tx_parsing(pq::network::FAKECHAIN); }
    ~open_gate() { pq::testing_close_tx_parsing(); }
  };

  struct regtest_chain
  {
    boost::filesystem::path dir;
    cryptonote::BlockchainAndPool bap;
    bool ok = false;
    regtest_chain()
    {
      dir = boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("vey-pq-wd-%%%%%%%%");
      boost::filesystem::create_directories(dir);
      cryptonote::BlockchainDB *db = cryptonote::new_db(cryptonote::FAKECHAIN);
      db->open(dir.string());
      static const std::pair<uint8_t, uint64_t> forks[] = {{1, 0}, {18, 1}, {pq::HF_VERSION_PQ_PAYMENT, 2}, {0, 0}};
      static const cryptonote::test_options options = {forks, 0};
      ok = bap.blockchain.init(db, cryptonote::FAKECHAIN, /*offline=*/true, &options, 0, nullptr);
      if (ok)
        ok = bap.tx_pool.init();
    }
    ~regtest_chain()
    {
      bap.tx_pool.deinit();
      bap.blockchain.deinit();
      pq::testing_close_tx_parsing();
      boost::system::error_code ec;
      boost::filesystem::remove_all(dir, ec);
    }
  };
}

TEST(pq_withdrawal, a_withdrawal_leaves_the_pool_once)
{
  const made &m = good();
  ASSERT_TRUE(m.ok);
  ASSERT_EQ(m.blob.size(), pq::TX_PREFIX_LEN + pq::FRAME_LEN_A8 + pq::WITHDRAWAL_LEN);
  EXPECT_EQ(uint8_t(m.blob[pq::TX_PREFIX_LEN + pq::CONTEXT_AT]), pq::CONTEXT_WITHDRAWAL);

  pq::payment p;
  ASSERT_EQ(pq::parse_payment(pq::network::FAKECHAIN, HF, bytes(m.blob), m.blob.size(), p), pq::verdict::OK);
  EXPECT_EQ(p.fee, AMOUNT + MINER_FEE);
  EXPECT_EQ(p.withdrawn, AMOUNT);
  EXPECT_EQ(p.miner_fee(), MINER_FEE);
  ASSERT_NE(p.withdrawal, nullptr);
  EXPECT_EQ(p.tags[0], m.tag);

  funded_pool f(m);
  EXPECT_EQ(f.pool.balance(), DEPOSIT);
  uint64_t fee = 0, withdrawn = 0;
  ASSERT_EQ(f.pool.add_payment(bytes(m.blob), m.blob.size(), &fee, &withdrawn), pq::verdict::OK);
  EXPECT_EQ(fee, AMOUNT + MINER_FEE);
  EXPECT_EQ(withdrawn, AMOUNT);
  // everything public that left is gone from the pool, whoever it was paid to
  EXPECT_EQ(f.pool.balance(), DEPOSIT - AMOUNT - MINER_FEE);
  EXPECT_TRUE(f.pool.is_spent(m.tag));
  // a second time, in the same block and in a later one
  EXPECT_EQ(f.pool.add_payment(bytes(m.blob), m.blob.size()), pq::verdict::DOUBLE_SPEND);
  ASSERT_EQ(f.pool.end_block(), pq::verdict::OK);
  ASSERT_EQ(f.pool.begin_block(HF), pq::verdict::OK);
  EXPECT_EQ(f.pool.add_payment(bytes(m.blob), m.blob.size()), pq::verdict::DOUBLE_SPEND);
  f.pool.abort_block();
  // disconnecting the block puts the value back and the withdrawal is valid again
  ASSERT_TRUE(f.pool.pop_block());
  EXPECT_EQ(f.pool.balance(), DEPOSIT);
  EXPECT_FALSE(f.pool.is_spent(m.tag));
  ASSERT_EQ(f.pool.begin_block(HF), pq::verdict::OK);
  EXPECT_EQ(f.pool.add_payment(bytes(m.blob), m.blob.size()), pq::verdict::OK);
}

TEST(pq_withdrawal, the_proof_binds_the_descriptor)
{
  const made &m = good();
  ASSERT_TRUE(m.ok);
  funded_pool f(m);
  const size_t descriptor_at = pq::TX_PREFIX_LEN + pq::FRAME_LEN_A8;

  // Cutting the descriptor off must not leave a plain payment whose whole fee is the
  // miner's: the frame says it is a withdrawal.
  EXPECT_EQ(f.pool.check_payment(HF, bytes(m.blob), descriptor_at), pq::verdict::BAD_WITHDRAWAL);

  // Any other descriptor: another amount, another address, another commitment, another
  // blinding factor, other scanning data.
  for (size_t at : {pq::WITHDRAWAL_AMOUNT_AT, pq::WITHDRAWAL_AMOUNT_AT + 7, pq::WITHDRAWAL_ADDRESS_AT, pq::WITHDRAWAL_COMMITMENT_AT + 31,
      pq::WITHDRAWAL_BLINDING_AT, pq::WITHDRAWAL_ENC_AMOUNT_AT, pq::WITHDRAWAL_VIEW_TAG_AT, pq::WITHDRAWAL_ANCHOR_AT, pq::WITHDRAWAL_LEN - 1})
  {
    blobdata other = m.blob;
    other[descriptor_at + at] ^= 1;
    EXPECT_EQ(f.pool.check_payment(HF, bytes(other), other.size()), pq::verdict::BAD_WITHDRAWAL) << at;
  }

  // Making the frame name the other descriptor, or no descriptor, changes the context,
  // and the proof was made for this context only.
  {
    blobdata other = m.blob;
    other[descriptor_at + pq::WITHDRAWAL_ADDRESS_AT] ^= 1;
    std::array<uint8_t, pq::CONTEXT_LEN> context;
    ASSERT_TRUE(pq::withdrawal_context(pq::network::FAKECHAIN, pq::PROFILE_A8, bytes(other) + descriptor_at, context));
    memcpy(&other[pq::TX_PREFIX_LEN + pq::CONTEXT_AT], context.data(), context.size());
    EXPECT_EQ(f.pool.check_payment(HF, bytes(other), other.size()), pq::verdict::BAD_PROOF);
  }
  {
    blobdata plain = m.blob.substr(0, descriptor_at);
    plain[pq::TX_PREFIX_LEN + pq::CONTEXT_AT] ^= 1;
    EXPECT_EQ(f.pool.check_payment(HF, bytes(plain), plain.size()), pq::verdict::BAD_PROOF);
  }
  // the context of one network or profile is not the context of another
  {
    std::array<uint8_t, pq::CONTEXT_LEN> here, testnet, a9;
    ASSERT_TRUE(pq::withdrawal_context(pq::network::FAKECHAIN, pq::PROFILE_A8, m.descriptor.data(), here));
    ASSERT_TRUE(pq::withdrawal_context(pq::network::TESTNET, pq::PROFILE_A8, m.descriptor.data(), testnet));
    ASSERT_TRUE(pq::withdrawal_context(pq::network::FAKECHAIN, pq::PROFILE_A9, m.descriptor.data(), a9));
    EXPECT_EQ(memcmp(here.data(), bytes(m.blob) + pq::TX_PREFIX_LEN + pq::CONTEXT_AT, here.size()), 0);
    EXPECT_NE(here, testnet);
    EXPECT_NE(here, a9);
    // mainnet has its own tag, so its own context for the same descriptor
    std::array<uint8_t, pq::CONTEXT_LEN> mainnet, mainnet_a9;
    ASSERT_TRUE(pq::withdrawal_context(pq::network::MAINNET, pq::PROFILE_A8, m.descriptor.data(), mainnet));
    ASSERT_TRUE(pq::withdrawal_context(pq::network::MAINNET, pq::PROFILE_A9, m.descriptor.data(), mainnet_a9));
    EXPECT_EQ(mainnet[0], pq::CONTEXT_WITHDRAWAL);
    EXPECT_NE(mainnet, here);
    EXPECT_NE(mainnet, testnet);
    EXPECT_NE(mainnet, a9);
    EXPECT_NE(mainnet, mainnet_a9);
    EXPECT_FALSE(pq::withdrawal_context(pq::network::STAGENET, pq::PROFILE_A8, m.descriptor.data(), here));
    EXPECT_FALSE(pq::withdrawal_context(pq::network::UNDEFINED, pq::PROFILE_A8, m.descriptor.data(), here));
  }
  // nothing above changed the pool
  EXPECT_EQ(f.pool.balance(), DEPOSIT);
  EXPECT_FALSE(f.pool.is_spent(m.tag));
  // and the untouched withdrawal is still good
  EXPECT_EQ(f.pool.check_payment(HF, bytes(m.blob), m.blob.size()), pq::verdict::OK);

  // Forbidden networks, whatever the fork version.
  for (pq::network n : {pq::network::STAGENET, pq::network::UNDEFINED})
  {
    pq::payment p;
    for (unsigned hf = 0; hf < 256; ++hf)
      EXPECT_EQ(pq::parse_payment(n, uint8_t(hf), bytes(m.blob), m.blob.size(), p), pq::verdict::NETWORK_FORBIDDEN);
  }
  // On mainnet this regtest withdrawal is not active before fork version 19 and has the
  // wrong network tag from it on.
  {
    pq::payment p;
    for (unsigned hf = 0; hf < 256; ++hf)
    {
      const pq::verdict v = pq::parse_payment(pq::network::MAINNET, uint8_t(hf), bytes(m.blob), m.blob.size(), p);
      if (hf < HF)
        EXPECT_EQ(v, pq::verdict::NOT_ACTIVE) << hf;
      else
        EXPECT_EQ(v, pq::verdict::BAD_HEADER) << hf;
    }
  }
  pq::payment p;
  EXPECT_EQ(pq::parse_payment(pq::network::FAKECHAIN, HF - 1, bytes(m.blob), m.blob.size(), p), pq::verdict::NOT_ACTIVE);
}

TEST(pq_withdrawal, a_plain_payment_cannot_carry_a_descriptor)
{
  // A saved lab frame is a plain payment: its context does not start with the marker.
  const made &m = good();
  ASSERT_TRUE(m.ok);
  pq::payment p;
  blobdata plain = m.blob.substr(0, pq::TX_PREFIX_LEN + pq::FRAME_LEN_A8);
  plain[pq::TX_PREFIX_LEN + pq::CONTEXT_AT] = 0x00;
  // header checks only: as a plain payment it parses, with a descriptor it does not
  EXPECT_EQ(pq::parse_payment(pq::network::FAKECHAIN, HF, bytes(plain), plain.size(), p), pq::verdict::OK);
  EXPECT_EQ(p.withdrawal, nullptr);
  EXPECT_EQ(p.withdrawn, 0u);
  EXPECT_EQ(p.miner_fee(), p.fee);
  blobdata with = plain;
  with.append(reinterpret_cast<const char *>(m.descriptor.data()), m.descriptor.size());
  EXPECT_EQ(pq::parse_payment(pq::network::FAKECHAIN, HF, bytes(with), with.size(), p), pq::verdict::BAD_WITHDRAWAL);
  // other lengths are no transaction at all
  for (size_t extra : {size_t(1), pq::WITHDRAWAL_LEN - 1, pq::WITHDRAWAL_LEN + 1})
  {
    blobdata odd = plain;
    odd.append(extra, '\0');
    EXPECT_EQ(pq::parse_payment(pq::network::FAKECHAIN, HF, bytes(odd), odd.size(), p), pq::verdict::BAD_LENGTH) << extra;
  }
}

TEST(pq_withdrawal, the_transaction_object_shows_the_output)
{
  const made &m = good();
  ASSERT_TRUE(m.ok);
  crypto::hash blob_hash;
  cryptonote::get_blob_hash(m.blob, blob_hash);

  {
    // gate closed (stagenet, or a process before it opens the gate): not a transaction
    transaction tx;
    EXPECT_FALSE(cryptonote::parse_and_validate_tx_from_blob(m.blob, tx));
    cryptonote::unprunable_summary_t summary;
    EXPECT_FALSE(cryptonote::get_transaction_unprunable_summary(m.blob, summary));
  }

  open_gate gate;
  transaction tx;
  crypto::hash txid;
  ASSERT_TRUE(cryptonote::parse_and_validate_tx_from_blob(m.blob, tx, txid));
  EXPECT_TRUE(tx.is_pq_payment());
  EXPECT_NE(tx.pq_withdrawal(), nullptr);
  EXPECT_TRUE(tx.vin.empty());
  EXPECT_FALSE(tx.is_coinbase());
  EXPECT_EQ(tx.unlock_time, 0u);
  ASSERT_EQ(tx.vout.size(), 1u);
  EXPECT_EQ(tx.vout[0].amount, 0u);
  ASSERT_EQ(tx.vout[0].target.type(), typeid(cryptonote::txout_to_carrot_v1));
  EXPECT_EQ(memcmp(&boost::get<cryptonote::txout_to_carrot_v1>(tx.vout[0].target).key, m.address.bytes, 32), 0);
  ASSERT_EQ(tx.rct_signatures.outPk.size(), 1u);
  EXPECT_TRUE(rct::equalKeys(tx.rct_signatures.outPk[0].mask, m.commitment));
  ASSERT_EQ(tx.rct_signatures.ecdhInfo.size(), 1u);
  EXPECT_EQ(memcmp(tx.rct_signatures.ecdhInfo[0].amount.bytes, &m.descriptor[pq::WITHDRAWAL_ENC_AMOUNT_AT], 8), 0);
  EXPECT_EQ(tx.rct_signatures.type, rct::RCTTypeNull);
  // stored and relayed as received; the id is the hash of all of it, descriptor included
  EXPECT_EQ(cryptonote::tx_to_blob(tx), m.blob);
  EXPECT_EQ(txid, blob_hash);
  EXPECT_EQ(cryptonote::get_transaction_hash(tx), blob_hash);
  EXPECT_EQ(cryptonote::get_transaction_weight(tx, m.blob.size()), m.blob.size());
  cryptonote::unprunable_summary_t summary;
  ASSERT_TRUE(cryptonote::get_transaction_unprunable_summary(m.blob, summary));
  EXPECT_EQ(summary.unprunable_size, m.blob.size());
  EXPECT_EQ(summary.n_outputs, 1u);
  EXPECT_EQ(summary.n_inputs, 0u);
  rct::key commitment;
  ASSERT_TRUE(cryptonote::get_commitment(tx, 0, {}, commitment));
  EXPECT_TRUE(rct::equalKeys(commitment, m.commitment));

  // an object whose output has come apart from its descriptor is not written
  {
    transaction changed = tx;
    boost::get<cryptonote::txout_to_carrot_v1>(changed.vout[0].target).key.data[0] ^= 1;
    blobdata out;
    EXPECT_FALSE(cryptonote::t_serializable_object_to_blob(changed, out));
    changed = tx;
    changed.vout.clear();
    EXPECT_FALSE(cryptonote::t_serializable_object_to_blob(changed, out));
  }
  // without its descriptor the blob does not parse: the frame says one follows
  {
    transaction cut;
    EXPECT_FALSE(cryptonote::parse_and_validate_tx_from_blob(m.blob.substr(0, m.blob.size() - 1), cut));
    EXPECT_FALSE(cryptonote::parse_and_validate_tx_from_blob(m.blob.substr(0, pq::TX_PREFIX_LEN + pq::FRAME_LEN_A8), cut));
    EXPECT_FALSE(cryptonote::get_transaction_unprunable_summary(m.blob.substr(0, pq::TX_PREFIX_LEN + pq::FRAME_LEN_A8), summary));
    EXPECT_FALSE(cryptonote::get_transaction_unprunable_summary(m.blob + std::string(1, '\0'), summary));
  }

  // what the wallet scans: the same output behind a version 2 prefix, same id
  transaction view = tx;
  tools::wallet::pq_withdrawal_to_received_form(view);
  EXPECT_EQ(view.version, 2u);
  ASSERT_EQ(view.vin.size(), 1u);
  ASSERT_EQ(view.vin[0].type(), typeid(cryptonote::txin_to_key));
  EXPECT_EQ(memcmp(&boost::get<cryptonote::txin_to_key>(view.vin[0]).k_image, m.tag.data(), 32), 0);
  ASSERT_EQ(view.vout.size(), 1u);
  EXPECT_EQ(cryptonote::get_transaction_hash(view), blob_hash);
  crypto::public_key ephemeral = cryptonote::get_tx_pub_key_from_extra(view);
  EXPECT_EQ(memcmp(&ephemeral, &m.descriptor[pq::WITHDRAWAL_EPHEMERAL_AT], 32), 0);
  ASSERT_EQ(view.rct_signatures.outPk.size(), 1u);
  EXPECT_TRUE(rct::equalKeys(view.rct_signatures.outPk[0].mask, m.commitment));
  // a plain payment is left alone
  transaction plain_view;
  plain_view.version = pq::PQ_TX_VERSION;
  plain_view.extra.assign(1 + pq::FRAME_LEN_A8, 0);
  plain_view.extra[0] = pq::PROFILE_A8;
  tools::wallet::pq_withdrawal_to_received_form(plain_view);
  EXPECT_EQ(plain_view.version, pq::PQ_TX_VERSION);
}

TEST(pq_withdrawal, the_node_checks_the_output)
{
  const made &m = good();
  const made &bad = bad_commitment();
  ASSERT_TRUE(m.ok);
  ASSERT_TRUE(bad.ok);

  regtest_chain c;
  ASSERT_TRUE(c.ok);
  transaction tx, bad_tx;
  ASSERT_TRUE(cryptonote::parse_and_validate_tx_from_blob(m.blob, tx));
  ASSERT_TRUE(cryptonote::parse_and_validate_tx_from_blob(bad.blob, bad_tx));

  // This chain has no notes, so a withdrawal that passes the output rules is stopped at
  // the next rule, the root; one that does not pass them is stopped by them.
  uint64_t miner_fee = 0;
  EXPECT_EQ(c.bap.blockchain.pq_check_tx(tx, HF, miner_fee), pq::verdict::UNKNOWN_ANCHOR);
  // the commitment does not open to the amount that would leave the pool for it
  EXPECT_EQ(c.bap.blockchain.pq_check_tx(bad_tx, HF, miner_fee), pq::verdict::BAD_WITHDRAWAL);
  ASSERT_TRUE(c.bap.blockchain.pq_begin_block(HF));
  EXPECT_EQ(c.bap.blockchain.pq_apply_tx(tx, HF, 0, miner_fee), pq::verdict::UNKNOWN_ANCHOR);
  EXPECT_EQ(c.bap.blockchain.pq_apply_tx(bad_tx, HF, 0, miner_fee), pq::verdict::BAD_WITHDRAWAL);
  c.bap.blockchain.pq_abort_block();
  // In the pool module alone the second frame is a valid proof: it is the node's rule,
  // not the proof, that ties the commitment to the amount.
  {
    funded_pool f(bad);
    EXPECT_EQ(f.pool.check_payment(HF, reinterpret_cast<const uint8_t *>(bad.blob.data()), bad.blob.size()), pq::verdict::OK);
  }
  // before activation
  EXPECT_EQ(c.bap.blockchain.pq_check_tx(tx, HF - 1, miner_fee), pq::verdict::NOT_ACTIVE);
  // the pool does not take either
  for (const transaction *t : {&tx, &bad_tx})
  {
    transaction copy = *t;
    cryptonote::tx_verification_context tvc{};
    EXPECT_FALSE(c.bap.tx_pool.add_tx(copy, tvc, cryptonote::relay_method::local, false, HF));
    EXPECT_TRUE(tvc.m_verifivation_failed);
  }
  EXPECT_EQ(c.bap.tx_pool.get_transactions_count(true), 0u);
}

TEST(pq_withdrawal, mainnet_and_stagenet_nodes_refuse_this_withdrawal)
{
  const made &m = good();
  ASSERT_TRUE(m.ok);
  transaction tx;
  {
    open_gate gate; // only to build the object; a stagenet process could not even parse it
    ASSERT_TRUE(cryptonote::parse_and_validate_tx_from_blob(m.blob, tx));
  }
  for (cryptonote::network_type nettype : {cryptonote::MAINNET, cryptonote::STAGENET})
  {
    const boost::filesystem::path dir = boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("vey-pq-wd-%%%%%%%%");
    boost::filesystem::create_directories(dir);
    {
      cryptonote::BlockchainAndPool bap;
      cryptonote::BlockchainDB *db = cryptonote::new_db(nettype);
      db->open(dir.string());
      ASSERT_TRUE(bap.blockchain.init(db, nettype, /*offline=*/true, nullptr, 0, nullptr));
      ASSERT_TRUE(bap.tx_pool.init());
      const bool mainnet = nettype == cryptonote::MAINNET;
      // a mainnet node opens the gate (PQ payments activate there); a stagenet node never
      EXPECT_EQ(pq::tx_parsing_enabled(), mainnet);
      for (unsigned hf = 0; hf < 256; ++hf)
      {
        uint64_t miner_fee = 0;
        const pq::verdict checked = bap.blockchain.pq_check_tx(tx, uint8_t(hf), miner_fee);
        const pq::verdict applied = bap.blockchain.pq_apply_tx(tx, uint8_t(hf), 0, miner_fee);
        if (!mainnet)
        {
          EXPECT_EQ(checked, pq::verdict::NETWORK_FORBIDDEN) << hf;
          EXPECT_EQ(applied, pq::verdict::NETWORK_FORBIDDEN) << hf;
        }
        else
        {
          // before activation: not active; after: a regtest frame has the wrong tag
          EXPECT_EQ(checked, hf < HF ? pq::verdict::NOT_ACTIVE : pq::verdict::BAD_HEADER) << hf;
          // no PQ block is open, so nothing can be applied
          EXPECT_EQ(applied, pq::verdict::NO_BLOCK) << hf;
        }
      }
      for (uint8_t hf : {uint8_t(HF - 1), uint8_t(HF)})
      {
        transaction copy = tx;
        cryptonote::tx_verification_context tvc{};
        EXPECT_FALSE(bap.tx_pool.add_tx(copy, tvc, cryptonote::relay_method::local, false, hf));
        EXPECT_TRUE(tvc.m_verifivation_failed);
      }
      EXPECT_EQ(bap.tx_pool.get_transactions_count(true), 0u);
      bap.tx_pool.deinit();
      bap.blockchain.deinit();
      pq::testing_close_tx_parsing();
    }
    boost::system::error_code ec;
    boost::filesystem::remove_all(dir, ec);
  }
}
