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

// Post-quantum (experimental, testnet only) payments: node-level tests.
//
// tests/unit_tests/pq_payment.cpp tests the rules of the PQ module on their own. This file
// tests how the node carries them: the transaction parser and its gate, the fork tables,
// the database table, the transaction pool and the block-level entry points, each on a
// real mainnet and stagenet chain object as well as on a regtest one. Two statements:
// a stagenet node refuses PQ payments and deposits on every path, and a mainnet node
// refuses them below MAINNET_PQ_ACTIVATION_HEIGHT and applies the test-network rules
// from it on, with its own network tag.

#include <array>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <boost/filesystem.hpp>

#include "gtest/gtest.h"

#include "blockchain_db/blockchain_db.h"
#include "cryptonote_basic/cryptonote_basic.h"
#include "cryptonote_basic/cryptonote_format_utils.h"
#include "cryptonote_core/blockchain.h"
#include "cryptonote_core/blockchain_and_pool.h"
#include "cryptonote_core/cryptonote_core.h"
#include "cryptonote_core/tx_pool.h"
#include "cryptonote_core/tx_verification_utils.h"
#include "hardforks/hardforks.h"
#include "pq/pq_payment.h"
#include "pq/pq_pool.h"
#include "pq/pq_tx.h"
#include "wallet/wallet2.h"

#ifndef PQ_TEST_DATA_DIR
#error "define PQ_TEST_DATA_DIR to the directory holding the PQ test frames"
#endif

namespace
{
  using cryptonote::blobdata;
  using cryptonote::network_type;
  using cryptonote::transaction;

  blobdata read_file(const std::string &name)
  {
    std::ifstream in(std::string(PQ_TEST_DATA_DIR) + "/" + name, std::ios::binary);
    EXPECT_TRUE(in.good()) << name;
    return blobdata((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  }

  // version byte, profile byte, frame
  blobdata pq_tx_blob(uint8_t profile, const blobdata &frame)
  {
    blobdata blob;
    blob.push_back(char(pq::PQ_TX_VERSION));
    blob.push_back(char(profile));
    blob += frame;
    return blob;
  }

  // Opens the parse gate for the lifetime of the object, as a mainnet, testnet or regtest
  // process does when it starts, and closes it again so the next test starts with it closed.
  struct open_gate
  {
    open_gate() { EXPECT_TRUE(pq::enable_tx_parsing(pq::network::FAKECHAIN)); }
    ~open_gate() { pq::testing_close_tx_parsing(); }
  };

  // A PQ payment as a transaction object. A stagenet process can never obtain one from a
  // blob; the tests that need one there build it while the gate is open.
  transaction parsed_pq_payment(const blobdata &blob)
  {
    open_gate gate;
    transaction tx;
    EXPECT_TRUE(cryptonote::parse_and_validate_tx_from_blob(blob, tx));
    return tx;
  }

  // An ordinary-looking version 2 transaction that carries a deposit marker. It is not a
  // valid spend; the tests only look at what happens to it before its proofs matter.
  transaction marked_transaction(uint64_t fee, uint64_t deposit_amount, bool with_marker = true, const pq::digest *opening = nullptr)
  {
    transaction tx;
    tx.version = 2;
    tx.unlock_time = 0;
    cryptonote::txin_to_key in{};
    in.amount = 0;
    in.k_image = crypto::key_image{};
    in.k_image.data[0] = 1;
    tx.vin.push_back(in);
    tx.extra = {0x01};
    tx.extra.resize(33, 0x42);
    if (with_marker)
    {
      pq::deposit d{};
      d.opening[0] = 7;
      if (opening)
        d.opening = *opening;
      d.amount = deposit_amount;
      pq::append_deposit(tx.extra, d);
    }
    tx.rct_signatures.type = rct::RCTTypeFcmpPlusPlus;
    tx.rct_signatures.txnFee = fee;
    return tx;
  }

  // A chain object over a real LMDB database in a temporary directory.
  struct chain
  {
    boost::filesystem::path dir;
    cryptonote::BlockchainAndPool bap;
    bool ok = false;

    explicit chain(network_type nettype, bool with_pq_fork = true)
    {
      dir = boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("vey-pq-node-%%%%%%%%");
      boost::filesystem::create_directories(dir);
      cryptonote::BlockchainDB *db = cryptonote::new_db(nettype);
      db->open(dir.string());
      static const std::pair<uint8_t, uint64_t> forks_pq[] = {{1, 0}, {18, 1}, {pq::HF_VERSION_PQ_PAYMENT, 2}, {0, 0}};
      static const std::pair<uint8_t, uint64_t> forks_no_pq[] = {{1, 0}, {18, 1}, {0, 0}};
      static const cryptonote::test_options options_pq = {forks_pq, 0};
      static const cryptonote::test_options options_no_pq = {forks_no_pq, 0};
      const cryptonote::test_options *options = nettype == cryptonote::FAKECHAIN ? (with_pq_fork ? &options_pq : &options_no_pq) : nullptr;
      ok = bap.blockchain.init(db, nettype, /*offline=*/true, options, 0, nullptr);
      if (ok)
        ok = bap.tx_pool.init();
    }

    ~chain()
    {
      bap.tx_pool.deinit();
      bap.blockchain.deinit();
      pq::testing_close_tx_parsing();
      boost::system::error_code ec;
      boost::filesystem::remove_all(dir, ec);
    }

    cryptonote::Blockchain &bc() { return bap.blockchain; }
    cryptonote::tx_memory_pool &pool() { return bap.tx_pool; }
  };

  bool table_has_version(const hardfork_t *table, size_t n, uint8_t version)
  {
    for (size_t i = 0; i < n; ++i)
      if (table[i].version >= version)
        return true;
    return false;
  }

  const network_type FORBIDDEN_NETWORKS[] = {cryptonote::STAGENET};

  pq::digest hex32(const char *hex)
  {
    pq::digest d{};
    for (size_t i = 0; i < 32; ++i)
      d[i] = uint8_t(std::stoul(std::string(hex + 2 * i, 2), nullptr, 16));
    return d;
  }

  // tests/data/pq/mainnet.json: the two deposits that fund mainnet.a8 and mainnet-respend.a8
  const char *const MAINNET_OPENINGS[2] = {"bc3b432db96b9c01696e64454bccb77bb4e95dfc4d1f3abcfc25777fbc612666",
                                           "1faf593f88e8c185061beda2392120bfe2e5996a5dd53a6f4e5e73e389f35413"};
  const uint64_t MAINNET_AMOUNTS[2] = {61, 47};
  constexpr uint64_t H = pq::MAINNET_PQ_ACTIVATION_HEIGHT;
}

// ---------------------------------------------------------------------------------------
// fork tables
// ---------------------------------------------------------------------------------------

TEST(pq_node, stagenet_fork_table_has_no_pq_entry)
{
  EXPECT_FALSE(table_has_version(stagenet_hard_forks, num_stagenet_hard_forks, pq::HF_VERSION_PQ_PAYMENT));
}

TEST(pq_node, mainnet_fork_table_ends_with_the_pq_entry)
{
  ASSERT_EQ(num_mainnet_hard_forks, 19u);
  const hardfork_t &last = mainnet_hard_forks[num_mainnet_hard_forks - 1];
  EXPECT_EQ(last.version, pq::HF_VERSION_PQ_PAYMENT);
  EXPECT_EQ(last.height, H);
  EXPECT_EQ(last.threshold, 0);
  EXPECT_EQ(last.time, pq::MAINNET_PQ_ACTIVATION_TIME);
  EXPECT_EQ(mainnet_hard_forks[num_mainnet_hard_forks - 2].version, 18);
  EXPECT_GT(last.height, mainnet_hard_forks[num_mainnet_hard_forks - 2].height);
  EXPECT_EQ(MAX_HF_VERSION, pq::HF_VERSION_PQ_PAYMENT);
  // expected around 00:00-02:00 UTC on 1 January 2027 (status messages only)
  EXPECT_GE(pq::MAINNET_PQ_ACTIVATION_TIME, 1798761600);
  EXPECT_LT(pq::MAINNET_PQ_ACTIVATION_TIME, 1798761600 + 3 * 3600);
}

// The version each mainnet height runs at, as the node's own fork object sees it.
TEST(pq_node, mainnet_heights_map_to_fork_versions)
{
  chain c(cryptonote::MAINNET);
  ASSERT_TRUE(c.ok);
  EXPECT_EQ(c.bc().get_ideal_hard_fork_version(1), 1);
  EXPECT_EQ(c.bc().get_ideal_hard_fork_version(H - 1), 18);
  EXPECT_EQ(c.bc().get_ideal_hard_fork_version(H), pq::HF_VERSION_PQ_PAYMENT);
  EXPECT_EQ(c.bc().get_ideal_hard_fork_version(H + 1), pq::HF_VERSION_PQ_PAYMENT);
  EXPECT_FALSE(c.bc().pq_active(c.bc().get_ideal_hard_fork_version(H - 1)));
  EXPECT_TRUE(c.bc().pq_active(c.bc().get_ideal_hard_fork_version(H)));
  // the existing schedule below is unchanged
  EXPECT_EQ(c.bc().get_ideal_hard_fork_version(24000 - 1), 16);
  EXPECT_EQ(c.bc().get_ideal_hard_fork_version(24000), 17);
  EXPECT_EQ(c.bc().get_ideal_hard_fork_version(24720), 18);
}

TEST(pq_node, testnet_fork_table_ends_with_the_pq_entry)
{
  ASSERT_GT(num_testnet_hard_forks, 2u);
  const hardfork_t &last = testnet_hard_forks[num_testnet_hard_forks - 1];
  EXPECT_EQ(last.version, pq::HF_VERSION_PQ_PAYMENT);
  EXPECT_EQ(last.height, uint64_t(VEYLORAH_TESTNET_PQ_HEIGHT));
  EXPECT_EQ(testnet_hard_forks[num_testnet_hard_forks - 2].version, 18);
  EXPECT_GT(last.height, testnet_hard_forks[num_testnet_hard_forks - 2].height);
}

// ---------------------------------------------------------------------------------------
// the parse gate and the transaction parser
// ---------------------------------------------------------------------------------------

TEST(pq_node, gate_cannot_be_opened_for_stagenet)
{
  pq::testing_close_tx_parsing();
  EXPECT_FALSE(pq::enable_tx_parsing(pq::network::STAGENET));
  EXPECT_FALSE(pq::tx_parsing_enabled());
  EXPECT_FALSE(pq::enable_tx_parsing(pq::network::UNDEFINED));
  EXPECT_FALSE(pq::tx_parsing_enabled());
  EXPECT_TRUE(pq::enable_tx_parsing(pq::network::TESTNET));
  EXPECT_TRUE(pq::tx_parsing_enabled());
  pq::testing_close_tx_parsing();
  EXPECT_FALSE(pq::tx_parsing_enabled());
  EXPECT_TRUE(pq::enable_tx_parsing(pq::network::MAINNET));
  EXPECT_TRUE(pq::tx_parsing_enabled());
  pq::testing_close_tx_parsing();
  EXPECT_FALSE(pq::tx_parsing_enabled());
}

// What a stagenet process (and every release before this one) does with a PQ payment.
TEST(pq_node, closed_gate_parser_refuses_pq_payments)
{
  pq::testing_close_tx_parsing();
  for (const char *name : {"chain.a8", "testnet.a8", "mainnet.a8", "two.a8", "pilot.a8"})
  {
    const blobdata blob = pq_tx_blob(pq::PROFILE_A8, read_file(name));
    transaction tx;
    crypto::hash txid;
    EXPECT_FALSE(cryptonote::parse_and_validate_tx_from_blob(blob, tx)) << name;
    EXPECT_FALSE(cryptonote::parse_and_validate_tx_from_blob(blob, tx, txid)) << name;
    EXPECT_FALSE(cryptonote::parse_and_validate_tx_base_from_blob(blob, tx)) << name;
    cryptonote::transaction_prefix prefix;
    EXPECT_FALSE(cryptonote::parse_and_validate_tx_prefix_from_blob(blob, prefix)) << name;
    cryptonote::unprunable_summary_t summary;
    EXPECT_FALSE(cryptonote::get_transaction_unprunable_summary(blob, summary)) << name;
  }
  const blobdata a9 = pq_tx_blob(pq::PROFILE_A9, read_file("standalone.a9"));
  transaction tx;
  EXPECT_FALSE(cryptonote::parse_and_validate_tx_from_blob(a9, tx));
}

TEST(pq_node, open_gate_parses_and_round_trips_pq_payments)
{
  open_gate gate;
  for (const char *name : {"chain.a8", "testnet.a8", "two.a8"})
  {
    const blobdata blob = pq_tx_blob(pq::PROFILE_A8, read_file(name));
    ASSERT_EQ(blob.size(), pq::TX_PREFIX_LEN + pq::FRAME_LEN_A8);
    transaction tx;
    crypto::hash txid;
    ASSERT_TRUE(cryptonote::parse_and_validate_tx_from_blob(blob, tx, txid)) << name;
    EXPECT_TRUE(tx.is_pq_payment());
    EXPECT_TRUE(tx.vin.empty());
    EXPECT_TRUE(tx.vout.empty());
    EXPECT_EQ(tx.unlock_time, 0u);
    EXPECT_FALSE(tx.pruned);
    EXPECT_FALSE(tx.is_coinbase());
    ASSERT_EQ(tx.extra.size(), 1 + pq::FRAME_LEN_A8);
    EXPECT_EQ(tx.extra[0], pq::PROFILE_A8);
    // the blob that is stored and relayed is exactly the blob that was received
    EXPECT_EQ(cryptonote::tx_to_blob(tx), blob);
    // the transaction id is the hash of the whole blob, whichever way it is asked for
    crypto::hash blob_hash;
    cryptonote::get_blob_hash(blob, blob_hash);
    EXPECT_EQ(txid, blob_hash);
    EXPECT_EQ(cryptonote::get_transaction_hash(tx), blob_hash);
    transaction base;
    ASSERT_TRUE(cryptonote::parse_and_validate_tx_base_from_blob(blob, base));
    EXPECT_FALSE(base.pruned);
    EXPECT_EQ(cryptonote::get_transaction_hash(base), blob_hash);
    // weight is the blob size; there is nothing to prune
    EXPECT_EQ(cryptonote::get_transaction_weight(tx, blob.size()), blob.size());
    cryptonote::unprunable_summary_t summary;
    ASSERT_TRUE(cryptonote::get_transaction_unprunable_summary(blob, summary));
    EXPECT_EQ(summary.unprunable_size, blob.size());
    EXPECT_EQ(tx.unprunable_size.load(), blob.size());
  }
}

TEST(pq_node, open_gate_still_refuses_malformed_pq_blobs)
{
  open_gate gate;
  const blobdata good = pq_tx_blob(pq::PROFILE_A8, read_file("chain.a8"));
  transaction tx;
  // truncated, extended, unknown profile, other versions
  EXPECT_FALSE(cryptonote::parse_and_validate_tx_from_blob(good.substr(0, good.size() - 1), tx));
  EXPECT_FALSE(cryptonote::parse_and_validate_tx_from_blob(good + std::string(1, '\0'), tx));
  EXPECT_FALSE(cryptonote::parse_and_validate_tx_from_blob(good.substr(0, 1), tx));
  EXPECT_FALSE(cryptonote::parse_and_validate_tx_from_blob(good.substr(0, 2), tx));
  blobdata bad = good;
  bad[1] = 7;
  EXPECT_FALSE(cryptonote::parse_and_validate_tx_from_blob(bad, tx));
  bad = good;
  bad[0] = 4;
  EXPECT_FALSE(cryptonote::parse_and_validate_tx_from_blob(bad, tx));
  bad[0] = 0;
  EXPECT_FALSE(cryptonote::parse_and_validate_tx_from_blob(bad, tx));
  // the A9 length under the A8 profile byte and the other way round
  EXPECT_FALSE(cryptonote::parse_and_validate_tx_from_blob(pq_tx_blob(pq::PROFILE_A8, read_file("standalone.a9")), tx));
  EXPECT_FALSE(cryptonote::parse_and_validate_tx_from_blob(pq_tx_blob(pq::PROFILE_A9, read_file("chain.a8")), tx));
}

TEST(pq_node, non_input_rules_refuse_version_3_when_the_gate_is_closed)
{
  const transaction tx = parsed_pq_payment(pq_tx_blob(pq::PROFILE_A8, read_file("chain.a8")));
  ASSERT_TRUE(tx.is_pq_payment());
  ASSERT_FALSE(pq::tx_parsing_enabled());
  for (uint8_t hf = 1; hf != 0; ++hf)
  {
    cryptonote::tx_verification_context tvc{};
    EXPECT_FALSE(cryptonote::ver_non_input_consensus(tx, tvc, hf)) << unsigned(hf);
    EXPECT_TRUE(tvc.m_verifivation_failed) << unsigned(hf);
  }
}

// ---------------------------------------------------------------------------------------
// the deposit marker
// ---------------------------------------------------------------------------------------

TEST(pq_node, deposit_marker_round_trip)
{
  pq::deposit d{};
  for (size_t i = 0; i < d.opening.size(); ++i)
    d.opening[i] = uint8_t(i + 1);
  d.amount = 0x0102030405060708ULL;

  std::vector<uint8_t> extra = {0x01};
  extra.resize(33, 0x55);
  pq::deposit found{};
  EXPECT_FALSE(pq::find_deposit(extra, found));
  pq::append_deposit(extra, d);
  ASSERT_EQ(extra.size(), 33 + pq::DEPOSIT_MARKER_LEN);
  ASSERT_TRUE(pq::find_deposit(extra, found));
  EXPECT_EQ(found.opening, d.opening);
  EXPECT_EQ(found.amount, d.amount);

  // every existing extra parser steps over the marker as an extra-nonce field
  std::vector<cryptonote::tx_extra_field> fields;
  ASSERT_TRUE(cryptonote::parse_tx_extra(extra, fields));
  ASSERT_EQ(fields.size(), 2u);
  cryptonote::tx_extra_nonce nonce;
  ASSERT_TRUE(cryptonote::find_tx_extra_field_by_type(fields, nonce));
  EXPECT_EQ(nonce.nonce.size(), pq::DEPOSIT_MARKER_LEN - 2);

  // found wherever it sits, and the first one counts
  std::vector<uint8_t> moved = extra;
  moved.push_back(0x02);
  moved.push_back(0x01);
  moved.push_back(0x00);
  ASSERT_TRUE(pq::find_deposit(moved, found));
  EXPECT_EQ(found.amount, d.amount);
  pq::deposit second = d;
  second.amount = 9;
  pq::append_deposit(moved, second);
  ASSERT_TRUE(pq::find_deposit(moved, found));
  EXPECT_EQ(found.amount, d.amount);

  // a damaged head or a truncated marker is not a marker
  for (size_t i = 0; i < sizeof(pq::DEPOSIT_MARKER_HEAD); ++i)
  {
    std::vector<uint8_t> damaged = extra;
    damaged[33 + i] ^= 1;
    EXPECT_FALSE(pq::find_deposit(damaged, found)) << i;
  }
  std::vector<uint8_t> truncated(extra.begin(), extra.end() - 1);
  EXPECT_FALSE(pq::find_deposit(truncated, found));

  // only a version 2, non-coinbase transaction can carry one
  transaction tx = marked_transaction(1000, 10);
  EXPECT_TRUE(cryptonote::Blockchain::get_pq_deposit_marker(tx, found));
  tx.version = 1;
  EXPECT_FALSE(cryptonote::Blockchain::get_pq_deposit_marker(tx, found));
  tx.version = 2;
  tx.vin.clear();
  tx.vin.push_back(cryptonote::txin_gen{5});
  EXPECT_FALSE(cryptonote::Blockchain::get_pq_deposit_marker(tx, found));
}

// ---------------------------------------------------------------------------------------
// a stagenet node
// ---------------------------------------------------------------------------------------

TEST(pq_node, stagenet_node_has_no_pq_pool_and_no_pq_table)
{
  for (network_type nettype : FORBIDDEN_NETWORKS)
  {
    chain c(nettype);
    ASSERT_TRUE(c.ok) << int(nettype);
    // starting the chain did not open the parse gate
    EXPECT_FALSE(pq::tx_parsing_enabled());
    EXPECT_FALSE(c.bc().pq_permitted());
    EXPECT_FALSE(c.bc().get_db().pq_table_available());
    for (unsigned hf = 0; hf < 256; ++hf)
      EXPECT_FALSE(c.bc().pq_active(uint8_t(hf))) << hf;
    cryptonote::Blockchain::pq_info info;
    ASSERT_TRUE(c.bc().get_pq_info(info));
    EXPECT_FALSE(info.permitted);
    EXPECT_FALSE(info.active);
    EXPECT_EQ(info.balance, 0u);
    EXPECT_EQ(info.notes, 0u);
    // nothing can be written to or read from a PQ table
    EXPECT_ANY_THROW(c.bc().get_db().pq_put_block_record(1, "x"));
    size_t seen = 0;
    EXPECT_TRUE(c.bc().get_db().pq_for_all_block_records([&](uint64_t, const cryptonote::blobdata_ref &) { ++seen; return true; }));
    EXPECT_EQ(seen, 0u);
    // there is no PQ block to open at any fork version
    for (unsigned hf = 0; hf < 256; ++hf)
      EXPECT_FALSE(c.bc().pq_begin_block(uint8_t(hf))) << hf;
  }
}

TEST(pq_node, stagenet_node_rejects_pq_payments_on_every_path)
{
  // payments that are fully valid on regtest, the test network and mainnet
  for (const char *name : {"chain.a8", "testnet.a8", "mainnet.a8"})
  {
    const blobdata blob = pq_tx_blob(pq::PROFILE_A8, read_file(name));
    const transaction tx_template = parsed_pq_payment(blob);
    crypto::hash txid;
    cryptonote::get_blob_hash(blob, txid);

    for (network_type nettype : FORBIDDEN_NETWORKS)
    {
      chain c(nettype);
      ASSERT_TRUE(c.ok);
      ASSERT_FALSE(pq::tx_parsing_enabled());

      // 1. the parser, which is where a stagenet node stops in practice
      transaction parsed;
      EXPECT_FALSE(cryptonote::parse_and_validate_tx_from_blob(blob, parsed));

      for (unsigned hf = 0; hf < 256; ++hf)
      {
        // 2. the block-level entry points, should a transaction object ever get there
        uint64_t miner_fee = 123;
        EXPECT_EQ(c.bc().pq_check_tx(tx_template, uint8_t(hf), miner_fee), pq::verdict::NETWORK_FORBIDDEN) << hf;
        EXPECT_EQ(c.bc().pq_apply_tx(tx_template, uint8_t(hf), 0, miner_fee), pq::verdict::NETWORK_FORBIDDEN) << hf;
        pq::payment p;
        blobdata storage;
        EXPECT_EQ(c.bc().pq_parse_payment(tx_template, uint8_t(hf), p, storage), pq::verdict::NETWORK_FORBIDDEN) << hf;
      }

      // 3. the transaction pool, by every way a transaction can arrive
      for (uint8_t hf : {uint8_t(1), uint8_t(16), uint8_t(18), uint8_t(19), uint8_t(255)})
      {
        for (cryptonote::relay_method method : {cryptonote::relay_method::none, cryptonote::relay_method::local,
            cryptonote::relay_method::forward, cryptonote::relay_method::stem, cryptonote::relay_method::fluff})
        {
          transaction tx = tx_template;
          cryptonote::tx_verification_context tvc{};
          EXPECT_FALSE(c.pool().add_tx(tx, txid, blob, blob.size(), tvc, method, false, hf)) << unsigned(hf);
          EXPECT_TRUE(tvc.m_verifivation_failed);
          EXPECT_FALSE(tvc.m_added_to_pool);
        }
        // as part of a block: refused as well, nothing enters the pool
        transaction tx = tx_template;
        cryptonote::tx_verification_context tvc{};
        EXPECT_FALSE(c.pool().add_tx(tx, txid, blob, blob.size(), tvc, cryptonote::relay_method::block, true, hf)) << unsigned(hf);
        EXPECT_TRUE(tvc.m_verifivation_failed);
        EXPECT_FALSE(tvc.m_added_to_pool);
      }
      EXPECT_EQ(c.pool().get_transactions_count(true), 0u);
      EXPECT_FALSE(c.pool().have_tx(txid, cryptonote::relay_category::all));
    }
  }
}

TEST(pq_node, stagenet_node_refuses_to_take_or_relay_deposits)
{
  for (network_type nettype : FORBIDDEN_NETWORKS)
  {
    chain c(nettype);
    ASSERT_TRUE(c.ok);

    for (uint8_t hf : {uint8_t(16), uint8_t(18), uint8_t(19), uint8_t(255)})
    {
      for (cryptonote::relay_method method : {cryptonote::relay_method::none, cryptonote::relay_method::local,
          cryptonote::relay_method::forward, cryptonote::relay_method::stem, cryptonote::relay_method::fluff})
      {
        // With the marker: refused by the PQ rule, before the fee is even looked at.
        transaction tx = marked_transaction(/*fee=*/0, /*deposit=*/1000000);
        cryptonote::tx_verification_context tvc{};
        EXPECT_FALSE(c.pool().add_tx(tx, tvc, method, false, hf)) << unsigned(hf);
        EXPECT_TRUE(tvc.m_verifivation_failed);
        EXPECT_TRUE(tvc.m_invalid_input);
        EXPECT_FALSE(tvc.m_fee_too_low);
        EXPECT_FALSE(tvc.m_added_to_pool);

        // The same transaction without the marker gets as far as the fee rule, which
        // shows it was the marker that stopped the first one.
        transaction plain = marked_transaction(/*fee=*/0, 0, /*with_marker=*/false);
        cryptonote::tx_verification_context plain_tvc{};
        EXPECT_FALSE(c.pool().add_tx(plain, plain_tvc, method, false, hf));
        EXPECT_TRUE(plain_tvc.m_fee_too_low);
        EXPECT_FALSE(plain_tvc.m_invalid_input);
      }
    }
    EXPECT_EQ(c.pool().get_transactions_count(true), 0u);
  }
}

TEST(pq_node, stagenet_consensus_gives_a_deposit_marker_no_meaning)
{
  // In a stagenet block the marker is inert: no pool is credited, because there is none,
  // and the miner may claim the whole declared fee exactly as before.
  for (network_type nettype : FORBIDDEN_NETWORKS)
  {
    chain c(nettype);
    ASSERT_TRUE(c.ok);
    const transaction tx = marked_transaction(/*fee=*/5000000, /*deposit=*/1000000);
    for (unsigned hf = 0; hf < 256; ++hf)
    {
      uint64_t miner_fee = 0;
      EXPECT_EQ(c.bc().pq_apply_tx(tx, uint8_t(hf), 5000000, miner_fee), pq::verdict::OK) << hf;
      EXPECT_EQ(miner_fee, 5000000u) << hf;
      miner_fee = 0;
      EXPECT_EQ(c.bc().pq_check_tx(tx, uint8_t(hf), miner_fee), pq::verdict::OK) << hf;
      EXPECT_EQ(miner_fee, 5000000u) << hf;
    }
    cryptonote::Blockchain::pq_info info;
    ASSERT_TRUE(c.bc().get_pq_info(info));
    EXPECT_FALSE(info.permitted);
    EXPECT_EQ(info.balance, 0u);
  }
}

TEST(pq_node, stagenet_wallet_refuses_to_build_a_deposit)
{
  for (network_type nettype : FORBIDDEN_NETWORKS)
  {
    tools::wallet2 wallet(nettype);
    // constructing the wallet did not open the parse gate
    EXPECT_FALSE(pq::tx_parsing_enabled());
    std::array<uint8_t, 32> opening{};
    opening[0] = 1;
    EXPECT_ANY_THROW(wallet.create_pq_deposit_transaction(1000000, opening, tools::fee_priority::Default, 0));
    EXPECT_ANY_THROW(wallet.pq_create_keys());
    EXPECT_FALSE(wallet.pq_has_keys());
  }
}

// ---------------------------------------------------------------------------------------
// a mainnet node: inert below MAINNET_PQ_ACTIVATION_HEIGHT, the PQ rules from it on
// ---------------------------------------------------------------------------------------

TEST(pq_node, mainnet_node_keeps_a_pq_pool_for_the_fork)
{
  chain c(cryptonote::MAINNET);
  ASSERT_TRUE(c.ok);
  // starting the chain opened the parse gate, as on the test network
  EXPECT_TRUE(pq::tx_parsing_enabled());
  EXPECT_TRUE(c.bc().pq_permitted());
  EXPECT_TRUE(c.bc().get_db().pq_table_available());
  for (unsigned hf = 0; hf < 256; ++hf)
    EXPECT_EQ(c.bc().pq_active(uint8_t(hf)), hf >= pq::HF_VERSION_PQ_PAYMENT) << hf;
  cryptonote::Blockchain::pq_info info;
  ASSERT_TRUE(c.bc().get_pq_info(info));
  EXPECT_TRUE(info.permitted);
  EXPECT_FALSE(info.active); // only the genesis block exists
  EXPECT_EQ(info.activation_height, H);
  EXPECT_EQ(info.balance, 0u);
  EXPECT_EQ(info.notes, 0u);
  EXPECT_EQ(info.blocks, 0u);
}

// Height H - 1 runs at fork version 18. A valid mainnet payment, and a deposit, are
// refused there on every path, with nothing changed.
TEST(pq_node, mainnet_refuses_pq_payments_and_deposits_before_the_activation_height)
{
  chain c(cryptonote::MAINNET);
  ASSERT_TRUE(c.ok);
  const uint8_t hf = c.bc().get_ideal_hard_fork_version(H - 1);
  ASSERT_EQ(hf, 18);
  ASSERT_EQ(c.bc().get_current_hard_fork_version(), 1); // the chain itself is at genesis

  for (const char *name : {"mainnet.a8", "testnet.a8", "chain.a8"})
  {
    const blobdata blob = pq_tx_blob(pq::PROFILE_A8, read_file(name));
    transaction tx;
    crypto::hash txid;
    ASSERT_TRUE(cryptonote::parse_and_validate_tx_from_blob(blob, tx, txid)) << name;
    ASSERT_TRUE(tx.is_pq_payment());

    // the transaction pool, by every way a transaction can arrive
    for (cryptonote::relay_method method : {cryptonote::relay_method::none, cryptonote::relay_method::local,
        cryptonote::relay_method::forward, cryptonote::relay_method::stem, cryptonote::relay_method::fluff})
    {
      transaction copy = tx;
      cryptonote::tx_verification_context tvc{};
      EXPECT_FALSE(c.pool().add_tx(copy, txid, blob, blob.size(), tvc, method, false, hf)) << name;
      EXPECT_TRUE(tvc.m_verifivation_failed);
      EXPECT_FALSE(tvc.m_added_to_pool);
    }
    // the block-level entry points: not active, and no PQ block can be opened, so a
    // block at this height holding it is invalid
    uint64_t miner_fee = 0;
    EXPECT_EQ(c.bc().pq_check_tx(tx, hf, miner_fee), pq::verdict::NOT_ACTIVE) << name;
    EXPECT_EQ(c.bc().pq_apply_tx(tx, hf, 0, miner_fee), pq::verdict::NO_BLOCK) << name;
    pq::payment p;
    blobdata storage;
    EXPECT_EQ(c.bc().pq_parse_payment(tx, hf, p, storage), pq::verdict::NOT_ACTIVE) << name;
    for (unsigned v = 0; v < pq::HF_VERSION_PQ_PAYMENT; ++v)
      EXPECT_EQ(c.bc().pq_check_tx(tx, uint8_t(v), miner_fee), pq::verdict::NOT_ACTIVE) << v;
  }
  EXPECT_FALSE(c.bc().pq_begin_block(hf));

  // A deposit is not taken into the pool or relayed (policy), and in a block before
  // activation the marker means nothing: the miner may claim the whole declared fee,
  // exactly as in every mainnet block so far.
  transaction deposit = marked_transaction(5000000, 1000000);
  cryptonote::tx_verification_context deposit_tvc{};
  EXPECT_FALSE(c.pool().add_tx(deposit, deposit_tvc, cryptonote::relay_method::local, false, hf));
  EXPECT_TRUE(deposit_tvc.m_invalid_input);
  for (unsigned v = 0; v < pq::HF_VERSION_PQ_PAYMENT; ++v)
  {
    uint64_t miner_fee = 0;
    EXPECT_EQ(c.bc().pq_apply_tx(deposit, uint8_t(v), 5000000, miner_fee), pq::verdict::OK) << v;
    EXPECT_EQ(miner_fee, 5000000u) << v;
    miner_fee = 0;
    EXPECT_EQ(c.bc().pq_check_tx(deposit, uint8_t(v), miner_fee), pq::verdict::OK) << v;
    EXPECT_EQ(miner_fee, 5000000u) << v;
  }

  EXPECT_EQ(c.pool().get_transactions_count(true), 0u);
  cryptonote::Blockchain::pq_info info;
  ASSERT_TRUE(c.bc().get_pq_info(info));
  EXPECT_EQ(info.balance, 0u);
  EXPECT_EQ(info.notes, 0u);
  EXPECT_EQ(info.blocks, 0u);
}

// Height H runs at fork version 19: deposits credit the pool and a mainnet payment goes
// through every PQ rule, which frames of the test network and regtest fail by their tag.
// (The whole path of a mainnet payment, proof included, on the pool object the node
// uses: pq_chain.deposit_pay_and_double_spend/2 in pq_payment.cpp.)
TEST(pq_node, mainnet_applies_the_pq_rules_from_the_activation_height)
{
  chain c(cryptonote::MAINNET);
  ASSERT_TRUE(c.ok);
  const uint8_t hf = c.bc().get_ideal_hard_fork_version(H);
  ASSERT_EQ(hf, pq::HF_VERSION_PQ_PAYMENT);
  cryptonote::Blockchain::pq_info info;

  const blobdata pay_blob = pq_tx_blob(pq::PROFILE_A8, read_file("mainnet.a8"));
  const blobdata testnet_blob = pq_tx_blob(pq::PROFILE_A8, read_file("testnet.a8"));
  const blobdata regtest_blob = pq_tx_blob(pq::PROFILE_A8, read_file("chain.a8"));
  transaction pay, testnet, regtest;
  crypto::hash pay_id, testnet_id;
  ASSERT_TRUE(cryptonote::parse_and_validate_tx_from_blob(pay_blob, pay, pay_id));
  ASSERT_TRUE(cryptonote::parse_and_validate_tx_from_blob(testnet_blob, testnet, testnet_id));
  ASSERT_TRUE(cryptonote::parse_and_validate_tx_from_blob(regtest_blob, regtest));

  // Past the network, fork, version, profile, length and header rules: the mainnet frame
  // stops only because its root is not on this chain; the others at their tag.
  uint64_t miner_fee = 0;
  EXPECT_EQ(c.bc().pq_check_tx(pay, hf, miner_fee), pq::verdict::UNKNOWN_ANCHOR);
  EXPECT_EQ(c.bc().pq_check_tx(testnet, hf, miner_fee), pq::verdict::BAD_HEADER);
  EXPECT_EQ(c.bc().pq_check_tx(regtest, hf, miner_fee), pq::verdict::BAD_HEADER);
  {
    transaction copy = pay;
    cryptonote::tx_verification_context tvc{};
    EXPECT_FALSE(c.pool().add_tx(copy, pay_id, pay_blob, pay_blob.size(), tvc, cryptonote::relay_method::local, false, hf));
    EXPECT_TRUE(tvc.m_verifivation_failed);
    EXPECT_TRUE(tvc.m_no_drop_offense); // an unknown root happens in normal operation
  }
  {
    transaction copy = testnet;
    cryptonote::tx_verification_context tvc{};
    EXPECT_FALSE(c.pool().add_tx(copy, testnet_id, testnet_blob, testnet_blob.size(), tvc, cryptonote::relay_method::local, false, hf));
    EXPECT_TRUE(tvc.m_invalid_input);
    EXPECT_FALSE(tvc.m_no_drop_offense);
  }

  // Block H: a PQ block opens; the two deposits that fund mainnet.a8 credit the pool and
  // leave the miner only the rest of the fee; the note tree reaches the root the
  // payment was proven against.
  ASSERT_TRUE(c.bc().pq_begin_block(hf));
  for (size_t i = 0; i < 2; ++i)
  {
    const pq::digest opening = hex32(MAINNET_OPENINGS[i]);
    const uint64_t fee = MAINNET_AMOUNTS[i] + 700;
    EXPECT_EQ(c.bc().pq_apply_tx(marked_transaction(fee, MAINNET_AMOUNTS[i], true, &opening), hf, fee, miner_fee), pq::verdict::OK);
    EXPECT_EQ(miner_fee, 700u);
  }
  ASSERT_TRUE(c.bc().get_pq_info(info));
  EXPECT_EQ(info.balance, 108u);
  EXPECT_EQ(info.notes, 2u);
  // inside the block that creates its root the payment cannot ride yet (as on testnet)
  EXPECT_EQ(c.bc().pq_apply_tx(pay, hf, 0, miner_fee), pq::verdict::UNKNOWN_ANCHOR);
  EXPECT_EQ(c.bc().pq_apply_tx(testnet, hf, 0, miner_fee), pq::verdict::BAD_HEADER);
  // a deposit the fee does not cover makes the block invalid
  {
    const pq::digest opening = hex32(MAINNET_OPENINGS[0]);
    EXPECT_EQ(c.bc().pq_apply_tx(marked_transaction(10, 61, true, &opening), hf, 10, miner_fee), pq::verdict::BAD_AMOUNT);
  }
  c.bc().pq_abort_block();
  ASSERT_TRUE(c.bc().get_pq_info(info));
  EXPECT_EQ(info.balance, 0u);
  EXPECT_EQ(info.notes, 0u);
}

TEST(pq_node, mainnet_wallet_has_no_pq_functions_before_activation)
{
  {
    // offline, so the wallet cannot see the fork: every PQ function is refused
    tools::wallet2 wallet(cryptonote::MAINNET);
    // a mainnet wallet must be able to step over PQ payments in blocks after activation
    EXPECT_TRUE(pq::tx_parsing_enabled());
    std::array<uint8_t, 32> opening{};
    opening[0] = 1;
    EXPECT_ANY_THROW(wallet.create_pq_deposit_transaction(1000000, opening, tools::fee_priority::Default, 0));
    EXPECT_ANY_THROW(wallet.pq_create_keys());
    EXPECT_ANY_THROW(wallet.pq_restore_keys(std::string(64, '1')));
    EXPECT_FALSE(wallet.pq_has_keys());
    EXPECT_ANY_THROW(wallet.pq_scan());
  }
  pq::testing_close_tx_parsing();
}

// ---------------------------------------------------------------------------------------
// a regtest node
// ---------------------------------------------------------------------------------------

TEST(pq_node, regtest_node_keeps_a_pq_pool)
{
  chain c(cryptonote::FAKECHAIN);
  ASSERT_TRUE(c.ok);
  EXPECT_TRUE(pq::tx_parsing_enabled());
  EXPECT_TRUE(c.bc().pq_permitted());
  EXPECT_TRUE(c.bc().get_db().pq_table_available());
  EXPECT_FALSE(c.bc().pq_active(18));
  EXPECT_TRUE(c.bc().pq_active(19));
  cryptonote::Blockchain::pq_info info;
  ASSERT_TRUE(c.bc().get_pq_info(info));
  EXPECT_TRUE(info.permitted);
  EXPECT_EQ(info.activation_height, 2u);
  EXPECT_EQ(info.balance, 0u);
  EXPECT_EQ(info.notes, 0u);
  EXPECT_EQ(info.blocks, 0u);
}

TEST(pq_node, regtest_before_activation_refuses_payments_and_deposits)
{
  // Only the genesis block exists: the chain is at fork version 18 for the next block.
  chain c(cryptonote::FAKECHAIN);
  ASSERT_TRUE(c.ok);
  const uint8_t hf = c.bc().get_current_hard_fork_version();
  ASSERT_LT(hf, pq::HF_VERSION_PQ_PAYMENT);

  const blobdata blob = pq_tx_blob(pq::PROFILE_A8, read_file("chain.a8"));
  transaction tx;
  crypto::hash txid;
  ASSERT_TRUE(cryptonote::parse_and_validate_tx_from_blob(blob, tx, txid));
  cryptonote::tx_verification_context tvc{};
  EXPECT_FALSE(c.pool().add_tx(tx, txid, blob, blob.size(), tvc, cryptonote::relay_method::local, false, hf));
  EXPECT_TRUE(tvc.m_verifivation_failed);
  uint64_t miner_fee = 0;
  EXPECT_EQ(c.bc().pq_check_tx(tx, hf, miner_fee), pq::verdict::NOT_ACTIVE);
  // outside a PQ block nothing can be applied
  EXPECT_EQ(c.bc().pq_apply_tx(tx, hf, 0, miner_fee), pq::verdict::NO_BLOCK);
  EXPECT_FALSE(c.bc().pq_begin_block(hf));

  transaction deposit = marked_transaction(5000000, 1000000);
  cryptonote::tx_verification_context deposit_tvc{};
  EXPECT_FALSE(c.pool().add_tx(deposit, deposit_tvc, cryptonote::relay_method::local, false, hf));
  EXPECT_TRUE(deposit_tvc.m_invalid_input);
  // before activation the marker is inert in a block, as it is on mainnet
  EXPECT_EQ(c.bc().pq_apply_tx(deposit, hf, 5000000, miner_fee), pq::verdict::OK);
  EXPECT_EQ(miner_fee, 5000000u);
}

TEST(pq_node, regtest_block_rules_for_deposits_and_payments)
{
  chain c(cryptonote::FAKECHAIN);
  ASSERT_TRUE(c.ok);
  const uint8_t hf = pq::HF_VERSION_PQ_PAYMENT;
  cryptonote::Blockchain::pq_info info;

  // A deposit whose fee field does not cover it is refused; so is an amount of zero.
  ASSERT_TRUE(c.bc().pq_begin_block(hf));
  uint64_t miner_fee = 0;
  EXPECT_EQ(c.bc().pq_apply_tx(marked_transaction(999999, 1000000), hf, 999999, miner_fee), pq::verdict::BAD_AMOUNT);
  EXPECT_EQ(c.bc().pq_apply_tx(marked_transaction(1000, 0), hf, 1000, miner_fee), pq::verdict::BAD_AMOUNT);
  // A covered deposit credits the pool and leaves the miner the rest.
  EXPECT_EQ(c.bc().pq_apply_tx(marked_transaction(1000700, 1000000), hf, 1000700, miner_fee), pq::verdict::OK);
  EXPECT_EQ(miner_fee, 700u);
  ASSERT_TRUE(c.bc().get_pq_info(info));
  EXPECT_EQ(info.balance, 1000000u);
  EXPECT_EQ(info.notes, 1u);
  // The same note twice is refused.
  EXPECT_EQ(c.bc().pq_apply_tx(marked_transaction(1000700, 1000000), hf, 1000700, miner_fee), pq::verdict::DUPLICATE_OUTPUT);
  // A payment whose root this chain never had is refused, in a block and in the pool.
  const blobdata blob = pq_tx_blob(pq::PROFILE_A8, read_file("chain.a8"));
  transaction payment;
  ASSERT_TRUE(cryptonote::parse_and_validate_tx_from_blob(blob, payment));
  EXPECT_EQ(c.bc().pq_apply_tx(payment, hf, 0, miner_fee), pq::verdict::UNKNOWN_ANCHOR);
  // Throwing the block away takes the deposit back out.
  c.bc().pq_abort_block();
  ASSERT_TRUE(c.bc().get_pq_info(info));
  EXPECT_EQ(info.balance, 0u);
  EXPECT_EQ(info.notes, 0u);
  EXPECT_EQ(c.bc().pq_check_tx(payment, hf, miner_fee), pq::verdict::UNKNOWN_ANCHOR);

  // pq_check_tx tries a deposit without leaving a trace.
  EXPECT_EQ(c.bc().pq_check_tx(marked_transaction(1000700, 1000000), hf, miner_fee), pq::verdict::OK);
  EXPECT_EQ(miner_fee, 700u);
  EXPECT_EQ(c.bc().pq_check_tx(marked_transaction(10, 1000000), hf, miner_fee), pq::verdict::BAD_AMOUNT);
  ASSERT_TRUE(c.bc().get_pq_info(info));
  EXPECT_EQ(info.balance, 0u);
  EXPECT_EQ(info.notes, 0u);
}

TEST(pq_node, regtest_without_the_pq_fork_never_activates)
{
  chain c(cryptonote::FAKECHAIN, /*with_pq_fork=*/false);
  ASSERT_TRUE(c.ok);
  EXPECT_TRUE(c.bc().pq_permitted());
  cryptonote::Blockchain::pq_info info;
  ASSERT_TRUE(c.bc().get_pq_info(info));
  EXPECT_FALSE(info.active);
  EXPECT_FALSE(c.bc().pq_begin_block(c.bc().get_current_hard_fork_version()));
}

// ---------------------------------------------------------------------------------------
// block records: what the database keeps of the pool
// ---------------------------------------------------------------------------------------

TEST(pq_node, pool_state_survives_a_round_trip_through_block_records)
{
  const std::vector<uint8_t> frame_bytes = [] { const blobdata f = read_file("chain.a8"); return std::vector<uint8_t>(f.begin(), f.end()); }();
  const blobdata blob = pq_tx_blob(pq::PROFILE_A8, read_file("chain.a8"));
  const uint8_t hf = pq::HF_VERSION_PQ_PAYMENT;

  // chain.json: the two deposits that fund chain.a8
  auto hex32 = [](const char *hex) {
    pq::digest d{};
    for (size_t i = 0; i < 32; ++i)
      d[i] = uint8_t(std::stoul(std::string(hex + 2 * i, 2), nullptr, 16));
    return d;
  };
  std::ifstream json(std::string(PQ_TEST_DATA_DIR) + "/chain.json");
  ASSERT_TRUE(json.good());
  const std::string text((std::istreambuf_iterator<char>(json)), std::istreambuf_iterator<char>());
  std::vector<std::pair<pq::digest, uint64_t>> deposits;
  for (size_t at = text.find("\"opening\""); at != std::string::npos; at = text.find("\"opening\"", at + 1))
  {
    const size_t quote = text.find('"', text.find(':', at));
    const std::string opening = text.substr(quote + 1, 64);
    const size_t amount_at = text.find("\"amount\"", at);
    ASSERT_NE(amount_at, std::string::npos);
    const uint64_t amount = std::stoull(text.substr(text.find(':', amount_at) + 1));
    deposits.emplace_back(hex32(opening.c_str()), amount);
  }
  ASSERT_EQ(deposits.size(), 2u);

  pq::pool_state live(pq::network::FAKECHAIN);
  std::vector<std::string> records;
  // block 1: both deposits; block 2: nothing; block 3: the payment
  ASSERT_EQ(live.begin_block(hf), pq::verdict::OK);
  for (const auto &d : deposits)
    ASSERT_EQ(live.add_deposit(d.first, d.second), pq::verdict::OK);
  ASSERT_EQ(live.end_block(), pq::verdict::OK);
  records.push_back(live.last_block_record());
  ASSERT_EQ(live.begin_block(hf), pq::verdict::OK);
  ASSERT_EQ(live.end_block(), pq::verdict::OK);
  records.push_back(live.last_block_record());
  ASSERT_EQ(live.begin_block(hf), pq::verdict::OK);
  uint64_t fee = 0;
  ASSERT_EQ(live.add_payment(reinterpret_cast<const uint8_t *>(blob.data()), blob.size(), &fee), pq::verdict::OK);
  ASSERT_EQ(live.end_block(), pq::verdict::OK);
  records.push_back(live.last_block_record());

  pq::pool_state loaded(pq::network::FAKECHAIN);
  for (const std::string &record : records)
    ASSERT_TRUE(loaded.load_block_record(record));
  EXPECT_EQ(loaded.blocks(), live.blocks());
  EXPECT_EQ(loaded.note_count(), live.note_count());
  EXPECT_EQ(loaded.balance(), live.balance());
  EXPECT_EQ(loaded.root(), live.root());
  // the loaded pool refuses the spent payment and can be unwound like the live one
  EXPECT_EQ(loaded.check_payment(hf, reinterpret_cast<const uint8_t *>(blob.data()), blob.size()), pq::verdict::DOUBLE_SPEND);
  ASSERT_TRUE(loaded.pop_block());
  ASSERT_TRUE(live.pop_block());
  EXPECT_EQ(loaded.root(), live.root());
  EXPECT_EQ(loaded.balance(), live.balance());
  EXPECT_EQ(loaded.check_payment(hf, reinterpret_cast<const uint8_t *>(blob.data()), blob.size()), pq::verdict::OK);
  ASSERT_TRUE(loaded.pop_block());
  ASSERT_TRUE(loaded.pop_block());
  EXPECT_EQ(loaded.note_count(), 0u);
  EXPECT_EQ(loaded.balance(), 0u);
  EXPECT_FALSE(loaded.pop_block());

  // records are refused out of order, twice, damaged, and on mainnet
  pq::pool_state strict(pq::network::FAKECHAIN);
  EXPECT_FALSE(strict.load_block_record(records[2]));
  EXPECT_FALSE(strict.load_block_record(std::string()));
  ASSERT_TRUE(strict.load_block_record(records[0]));
  EXPECT_FALSE(strict.load_block_record(records[0]));
  for (size_t at : {size_t(0), size_t(5), records[1].size() / 2, records[1].size() - 1})
  {
    std::string damaged = records[1];
    damaged[at] ^= 1;
    EXPECT_FALSE(strict.load_block_record(damaged)) << at;
  }
  EXPECT_FALSE(strict.load_block_record(records[1].substr(0, records[1].size() - 1)));
  EXPECT_EQ(strict.blocks(), 1u);
  ASSERT_TRUE(strict.load_block_record(records[1]));
  ASSERT_TRUE(strict.load_block_record(records[2]));
  EXPECT_EQ(strict.blocks(), 3u);

  for (pq::network n : {pq::network::MAINNET, pq::network::STAGENET, pq::network::UNDEFINED})
  {
    pq::pool_state forbidden(n);
    EXPECT_FALSE(forbidden.load_block_record(records[0]));
    EXPECT_EQ(forbidden.balance(), 0u);
    EXPECT_EQ(forbidden.note_count(), 0u);
  }
}

TEST(pq_node, database_keeps_block_records_on_regtest_only)
{
  chain c(cryptonote::FAKECHAIN);
  ASSERT_TRUE(c.ok);
  cryptonote::BlockchainDB &db = c.bc().get_db();
  ASSERT_TRUE(db.pq_table_available());
  db.pq_put_block_record(5, "five");
  db.pq_put_block_record(6, "six");
  db.pq_put_block_record(7, "seven");
  db.pq_put_block_record(6, "six again");
  std::vector<std::pair<uint64_t, std::string>> seen;
  ASSERT_TRUE(db.pq_for_all_block_records([&](uint64_t height, const cryptonote::blobdata_ref &record) {
    seen.emplace_back(height, std::string(record.data(), record.size()));
    return true;
  }));
  ASSERT_EQ(seen.size(), 3u);
  EXPECT_EQ(seen[0], std::make_pair(uint64_t(5), std::string("five")));
  EXPECT_EQ(seen[1], std::make_pair(uint64_t(6), std::string("six again")));
  EXPECT_EQ(seen[2], std::make_pair(uint64_t(7), std::string("seven")));
  db.pq_remove_block_records_from(6);
  seen.clear();
  ASSERT_TRUE(db.pq_for_all_block_records([&](uint64_t height, const cryptonote::blobdata_ref &record) {
    seen.emplace_back(height, std::string(record.data(), record.size()));
    return true;
  }));
  ASSERT_EQ(seen.size(), 1u);
  EXPECT_EQ(seen[0].first, 5u);
  db.pq_remove_block_records_from(0);
  seen.clear();
  ASSERT_TRUE(db.pq_for_all_block_records([&](uint64_t height, const cryptonote::blobdata_ref &) { seen.emplace_back(height, ""); return true; }));
  EXPECT_TRUE(seen.empty());
}
