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

// Veylorah regression tests for the v17 scaling constant and the mainnet activation guard.
// If a test here fails after an intentional owner decision, update the pinned value together with
// the decision note in docs/veylorah/.

#include "gtest/gtest.h"

#include "cryptonote_basic/cryptonote_basic_impl.h"
#include "cryptonote_basic/cryptonote_format_utils.h"
#include "cryptonote_config.h"
#include "cryptonote_core/blockchain.h"
#include "cryptonote_core/veylorah_miner_privacy.h"
#include "hardforks/hardforks.h"
#include "veylorah_upgrade_heights.h"

namespace
{
// Pinned by DECISION-FULL-REWARD-ZONE-V17.md (DECIDED by the owner on 25 Nov 2026: 300,000).
constexpr uint64_t PINNED_ZONE_V17 = 300000;
// Reward at a representative height: (2^64 - 1 - generated) >> 19, generated ~ 1.3M VEY.
constexpr uint64_t GENERATED = 1300000ull * COIN;
}

TEST(veylorah_v17_params, full_reward_zone_constant)
{
  EXPECT_EQ(VEYLORAH_FULL_REWARD_ZONE_V17, PINNED_ZONE_V17);
  EXPECT_EQ(CRYPTONOTE_BLOCK_GRANTED_FULL_REWARD_ZONE_V17, VEYLORAH_FULL_REWARD_ZONE_V17);
  EXPECT_NE(CRYPTONOTE_BLOCK_GRANTED_FULL_REWARD_ZONE_V17, 10000000u) << "stressnet value must not return";
  // pre-v17 zone unchanged (consensus of the live chain)
  EXPECT_EQ(cryptonote::get_min_block_weight(16), 300000u);
  EXPECT_EQ(cryptonote::get_min_block_weight(17), PINNED_ZONE_V17);
  EXPECT_EQ(cryptonote::get_min_block_weight(18), PINNED_ZONE_V17);
  // the owner approved the value on 25 Nov 2026 (mainnet heights are still unset: see mainnet_activation_guard)
  EXPECT_EQ(VEYLORAH_FULL_REWARD_ZONE_V17_OWNER_APPROVED, 1);
}

TEST(veylorah_v17_params, penalty_and_median_dynamics_at_zone)
{
  for (uint8_t v : {uint8_t(17), uint8_t(18)})
  {
    uint64_t base = 0, r = 0;
    ASSERT_TRUE(cryptonote::get_block_reward(0, 0, GENERATED, base, v));
    EXPECT_EQ(base, ((uint64_t)-1 - GENERATED) >> 19);
    // a median below the zone is raised to the zone ("make it soft")
    ASSERT_TRUE(cryptonote::get_block_reward(1000, PINNED_ZONE_V17, GENERATED, r, v));
    EXPECT_EQ(r, base) << "a block exactly at the zone is penalty-free";
    ASSERT_TRUE(cryptonote::get_block_reward(1000, PINNED_ZONE_V17 + 1, GENERATED, r, v));
    EXPECT_LT(r, base) << "one byte above the zone is penalised";
    // B = 1/2: penalty = R * B^2 = R/4
    const uint64_t W = PINNED_ZONE_V17 * 3 / 2, M = PINNED_ZONE_V17;
    ASSERT_TRUE(cryptonote::get_block_reward(0, W, GENERATED, r, v));
    EXPECT_EQ(r, static_cast<uint64_t>(boost::multiprecision::uint128_t(base) * W * (2 * M - W) / M / M));
    EXPECT_NEAR((double)r, base * 0.75, 2.0);
    ASSERT_TRUE(cryptonote::get_block_reward(0, 2 * PINNED_ZONE_V17, GENERATED, r, v));
    EXPECT_EQ(r, 0u) << "B = 1 takes the whole base reward";
    EXPECT_FALSE(cryptonote::get_block_reward(0, 2 * PINNED_ZONE_V17 + 1, GENERATED, r, v)) << "MB > 2 MN is invalid";
  }
  // v16 path unchanged
  uint64_t base16 = 0, r16 = 0;
  ASSERT_TRUE(cryptonote::get_block_reward(0, 300000, GENERATED, base16, 16));
  ASSERT_TRUE(cryptonote::get_block_reward(0, 300001, GENERATED, r16, 16));
  EXPECT_LT(r16, base16);
  // the largest FCMP++ tx fits inside the penalty-free zone
  EXPECT_LT(FCMP_PLUS_PLUS_MAX_TX_WEIGHT + CRYPTONOTE_COINBASE_BLOB_RESERVED_SIZE, PINNED_ZONE_V17);
}

TEST(veylorah_v17_params, wallet_fee_levels_at_zone)
{
  uint64_t base = 0;
  ASSERT_TRUE(cryptonote::get_block_reward(0, 0, GENERATED, base, 17));
  std::vector<uint64_t> fees;
  cryptonote::Blockchain::get_dynamic_base_fee_estimate_2026_scaling(base, 0, fees);
  ASSERT_EQ(fees.size(), 5u);
  // f_L = R * T_R / ZM^2 (M_FW is raised to the zone), rounded up to 2 significant digits
  const boost::multiprecision::uint128_t fl128 =
    boost::multiprecision::uint128_t(base) * DYNAMIC_FEE_REFERENCE_TRANSACTION_WEIGHT_V17 / PINNED_ZONE_V17 / PINNED_ZONE_V17;
  const uint64_t fl = static_cast<uint64_t>(fl128);
  EXPECT_EQ(fees[0], cryptonote::round_money_up(fl, CRYPTONOTE_SCALING_2021_FEE_ROUNDING_PLACES));
  EXPECT_EQ(fees[1], cryptonote::round_money_up(4 * fl, CRYPTONOTE_SCALING_2021_FEE_ROUNDING_PLACES));
  EXPECT_EQ(fees[2], cryptonote::round_money_up(16 * fl, CRYPTONOTE_SCALING_2021_FEE_ROUNDING_PLACES));
  EXPECT_EQ(fees[3], cryptonote::round_money_up(64 * fl, CRYPTONOTE_SCALING_2021_FEE_ROUNDING_PLACES));
  EXPECT_EQ(fees[4], cryptonote::round_money_up(2 * base / PINNED_ZONE_V17, CRYPTONOTE_SCALING_2021_FEE_ROUNDING_PLACES));
  // a median above the zone lowers the fee (scaling); below the zone it does not
  std::vector<uint64_t> fees_small, fees_big;
  cryptonote::Blockchain::get_dynamic_base_fee_estimate_2026_scaling(base, PINNED_ZONE_V17 / 2, fees_small);
  cryptonote::Blockchain::get_dynamic_base_fee_estimate_2026_scaling(base, PINNED_ZONE_V17 * 2, fees_big);
  EXPECT_EQ(fees_small, fees);
  EXPECT_LT(fees_big[0], fees[0]);
}

TEST(veylorah_v17_params, pre_v17_consensus_unchanged)
{
  // live mainnet schedule: v1..v16 at heights 1..16, then v17, v18 and (post-quantum) v19
  ASSERT_EQ(num_mainnet_hard_forks, 19u);
  for (size_t i = 0; i < 16; ++i)
  {
    EXPECT_EQ(mainnet_hard_forks[i].version, i + 1);
    EXPECT_EQ(mainnet_hard_forks[i].height, i + 1);
    EXPECT_EQ(mainnet_hard_forks[i].threshold, 0);
    EXPECT_EQ((uint64_t)mainnet_hard_forks[i].time, 1341378001ull + i);
  }
  EXPECT_EQ(cryptonote::veylorah::miner_privacy_mainnet_height, 10000u);
}

TEST(veylorah_v17_params, mainnet_activation_guard)
{
  EXPECT_EQ(mainnet_hard_forks[16].version, 17);
  EXPECT_EQ(mainnet_hard_forks[17].version, 18);
  EXPECT_EQ(mainnet_hard_forks[16].height, veylorah_upgrade::mainnet_v17_height);
  EXPECT_EQ(mainnet_hard_forks[17].height, veylorah_upgrade::mainnet_v18_height);
  EXPECT_EQ(mainnet_hard_forks[18].version, 19);
  EXPECT_GT(mainnet_hard_forks[18].height, mainnet_hard_forks[17].height);
  if (!veylorah_upgrade::mainnet_activation_set)
  {
    // unscheduled: v17/v18 are unreachable, the build keeps the v16 rules on mainnet
    EXPECT_EQ(veylorah_upgrade::mainnet_v17_height, veylorah_upgrade::mainnet_placeholder_v17_height);
    EXPECT_EQ(veylorah_upgrade::mainnet_v18_height, veylorah_upgrade::mainnet_placeholder_v18_height);
    EXPECT_GT(veylorah_upgrade::mainnet_v17_height, 300000000u);
    EXPECT_EQ(veylorah_upgrade::MAINNET_V17_HEIGHT, 0u);
    EXPECT_EQ(veylorah_upgrade::MAINNET_V18_HEIGHT, 0u);
  }
  else
  {
    EXPECT_EQ(VEYLORAH_FULL_REWARD_ZONE_V17_OWNER_APPROVED, 1);
    EXPECT_GT(veylorah_upgrade::mainnet_v17_height, cryptonote::veylorah::miner_privacy_mainnet_height);
    EXPECT_GT(veylorah_upgrade::mainnet_v18_height, veylorah_upgrade::mainnet_v17_height);
  }
  EXPECT_LT(veylorah_upgrade::mainnet_v18_height, (uint64_t)CRYPTONOTE_MAX_BLOCK_NUMBER);
}

TEST(veylorah_v17_params, timestamp_lock_anchors_are_this_chain)
{
  // real blocks of this chain, not constants carried over from another network
  EXPECT_EQ(veylorah_upgrade::mainnet_timestamp_lock_anchor_height, cryptonote::veylorah::miner_privacy_mainnet_height);
  EXPECT_EQ(veylorah_upgrade::mainnet_timestamp_lock_anchor_time, 1795867122u);
  EXPECT_EQ(veylorah_upgrade::testnet_timestamp_lock_anchor_height, 120u);
  EXPECT_EQ(veylorah_upgrade::testnet_timestamp_lock_anchor_time, 1795968413u);
  EXPECT_LT(veylorah_upgrade::mainnet_timestamp_lock_anchor_height, veylorah_upgrade::mainnet_v17_height);
}

TEST(veylorah_v17_params, timestamp_lock_uses_network_anchor)
{
  using cryptonote::get_last_locked_block_index;
  const uint64_t mh = veylorah_upgrade::mainnet_timestamp_lock_anchor_height;
  const uint64_t mt = veylorah_upgrade::mainnet_timestamp_lock_anchor_time;
  const uint64_t th = veylorah_upgrade::testnet_timestamp_lock_anchor_height;
  const uint64_t tt = veylorah_upgrade::testnet_timestamp_lock_anchor_time;

  // a date at the anchor maps to the anchor block
  EXPECT_EQ(get_last_locked_block_index(mt, 1, cryptonote::MAINNET), mh);
  EXPECT_EQ(get_last_locked_block_index(tt, 1, cryptonote::TESTNET), th);
  EXPECT_EQ(get_last_locked_block_index(tt, 1, cryptonote::STAGENET), th);
  EXPECT_EQ(get_last_locked_block_index(tt, 1, cryptonote::FAKECHAIN), th);

  // one block per 120 seconds, rounded down, in both directions
  EXPECT_EQ(get_last_locked_block_index(mt + 119, 1, cryptonote::MAINNET), mh);
  EXPECT_EQ(get_last_locked_block_index(mt + 120, 1, cryptonote::MAINNET), mh + 1);
  EXPECT_EQ(get_last_locked_block_index(mt - 119, 1, cryptonote::MAINNET), mh);
  EXPECT_EQ(get_last_locked_block_index(mt - 120, 1, cryptonote::MAINNET), mh - 1);

  // a date thirty days after the anchor is about thirty days of blocks later,
  // not millions of blocks away
  const uint64_t thirty_days = 30 * 24 * 60 * 60;
  EXPECT_EQ(get_last_locked_block_index(mt + thirty_days, 1, cryptonote::MAINNET), mh + thirty_days / 120);
  EXPECT_LT(get_last_locked_block_index(mt + thirty_days, 1, cryptonote::MAINNET), 100000u);

  // the two networks do not share an anchor
  EXPECT_NE(get_last_locked_block_index(mt, 1, cryptonote::MAINNET),
            get_last_locked_block_index(mt, 1, cryptonote::TESTNET));
}

TEST(veylorah_v17_params, timestamp_lock_other_forms_unchanged)
{
  using cryptonote::get_last_locked_block_index;
  for (const cryptonote::network_type nettype : {cryptonote::MAINNET, cryptonote::TESTNET, cryptonote::FAKECHAIN})
  {
    // no lock: the default spendable age
    EXPECT_EQ(get_last_locked_block_index(0, 500, nettype), 500 + CRYPTONOTE_DEFAULT_TX_SPENDABLE_AGE - 1);
    // height form: unlock height minus one
    EXPECT_EQ(get_last_locked_block_index(20000, 500, nettype), 19999u);
    EXPECT_EQ(get_last_locked_block_index(CRYPTONOTE_MAX_BLOCK_NUMBER - 1, 500, nettype),
              (uint64_t)CRYPTONOTE_MAX_BLOCK_NUMBER - 2);
  }
}

TEST(veylorah_v17_params, timestamp_lock_needs_known_network)
{
  const uint64_t t = veylorah_upgrade::mainnet_timestamp_lock_anchor_time;
  EXPECT_THROW(cryptonote::get_last_locked_block_index(t, 1, cryptonote::UNDEFINED), std::invalid_argument);
  // forms that never read the anchor are unaffected
  EXPECT_NO_THROW(cryptonote::get_last_locked_block_index(0, 1, cryptonote::UNDEFINED));
}
