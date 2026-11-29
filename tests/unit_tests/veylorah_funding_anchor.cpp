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

// Regression tests for the Option A funding anchor (veylorah_funding_anchor_v2) and its
// zero-anchor re-derivation.

#include "gtest/gtest.h"

#include <cstring>
#include <string>
#include <vector>

#include "carrot_core/core_types.h"
#include "cryptonote_basic/cryptonote_basic_impl.h"
#include "cryptonote_basic/cryptonote_format_utils.h"
#include "cryptonote_config.h"
#include "cryptonote_core/cryptonote_tx_utils.h"
#include "crypto/hash.h"

namespace
{
crypto::hash real_hash(const std::string& d) { return crypto::cn_fast_hash(d.data(), d.size()); }

carrot::janus_anchor_t prefix_of(const crypto::hash& h)
{
  carrot::janus_anchor_t a;
  memcpy(a.bytes, h.data, sizeof(a.bytes));
  return a;
}

// Hash that returns all zeros for the first `zeros` calls, then the real hash; records each input.
struct zero_then_real
{
  size_t zeros;
  std::vector<std::string>* seen;
  crypto::hash operator()(const std::string& d) const
  {
    seen->push_back(d);
    if (seen->size() <= zeros) return crypto::null_hash;
    return real_hash(d);
  }
};
}

TEST(veylorah_funding_anchor, normal_anchor_unchanged)
{
  // The anchor is the first 16 bytes of cn_fast_hash(domain), as before the zero guard.
  for (const cryptonote::network_type net : {cryptonote::TESTNET, cryptonote::MAINNET})
    for (const uint64_t height : {16ull, 120ull, 18300ull, 1000000ull})
      for (size_t i = 0; i < 4; ++i)
      {
        const std::string domain = cryptonote::veylorah_funding_anchor_domain_v2(height, i, net);
        const carrot::janus_anchor_t expected = prefix_of(real_hash(domain));
        ASSERT_FALSE(expected == carrot::janus_anchor_t{});
        EXPECT_TRUE(cryptonote::veylorah_funding_anchor_v2(height, i, net) == expected);
      }
  // Pinned domain format (consensus): changing it changes every funding output.
  EXPECT_EQ(cryptonote::veylorah_funding_anchor_domain_v2(120, 3, cryptonote::TESTNET), "Veylorah/devnet/funding-v2/120/3");
}

TEST(veylorah_funding_anchor, single_zero_rederives_once)
{
  std::vector<std::string> seen;
  const std::string domain = "Veylorah/devnet/funding-v2/120/0";
  const carrot::janus_anchor_t a = cryptonote::veylorah_derive_funding_anchor(domain, zero_then_real{1, &seen});
  ASSERT_EQ(seen.size(), 2u);
  EXPECT_EQ(seen[0], domain);
  EXPECT_EQ(seen[1], domain + "/nonzero/1");
  EXPECT_TRUE(a == prefix_of(real_hash(domain + "/nonzero/1")));
  EXPECT_FALSE(a == carrot::janus_anchor_t{});
}

TEST(veylorah_funding_anchor, repeated_zeros_advance_counter)
{
  std::vector<std::string> seen;
  const std::string domain = "Veylorah/devnet/funding-v2/121/2";
  const carrot::janus_anchor_t a = cryptonote::veylorah_derive_funding_anchor(domain, zero_then_real{3, &seen});
  ASSERT_EQ(seen.size(), 4u);
  EXPECT_EQ(seen[1], domain + "/nonzero/1");
  EXPECT_EQ(seen[2], domain + "/nonzero/2");
  EXPECT_EQ(seen[3], domain + "/nonzero/3");
  EXPECT_TRUE(a == prefix_of(real_hash(domain + "/nonzero/3")));
  // Deterministic: the same hash behaviour always gives the same anchor.
  std::vector<std::string> again;
  EXPECT_TRUE(cryptonote::veylorah_derive_funding_anchor(domain, zero_then_real{3, &again}) == a);
}

TEST(veylorah_funding_anchor, construction_and_validation_agree)
{
  // A Carrot (v18) testnet coinbase built by construct_miner_tx must pass the funding validator,
  // which recomputes every funding enote from veylorah_funding_anchor_v2.
  cryptonote::account_base miner;
  miner.generate();
  const uint8_t hf = 18;
  for (const uint64_t height : {200ull, 201ull, 5000ull})
  {
    const uint64_t generated = 1000ull * COIN;
    const uint64_t fee = 12345;
    uint64_t base_reward = 0;
    ASSERT_TRUE(cryptonote::get_block_reward(0, 0, generated, base_reward, hf));
    cryptonote::transaction tx;
    ASSERT_TRUE(cryptonote::construct_miner_tx(height, 0, generated, 0, fee,
      miner.get_keys().m_account_address, tx, cryptonote::blobdata(), 999, hf, cryptonote::TESTNET));
    EXPECT_TRUE(cryptonote::validate_veylorah_funding(tx, height, base_reward, fee, hf, cryptonote::TESTNET));
    // The validator really depends on the anchors: a coinbase checked at another height fails.
    EXPECT_FALSE(cryptonote::validate_veylorah_funding(tx, height + 1, base_reward, fee, hf, cryptonote::TESTNET));
    size_t miner_index = 99;
    EXPECT_TRUE(cryptonote::veylorah_miner_output_index(tx, hf, cryptonote::TESTNET, miner_index));
    EXPECT_LT(miner_index, 5u);
  }
}
