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

#include "gtest/gtest.h"

#include <cstdint>
#include <limits>
#include <vector>

#include "cryptonote_basic/cryptonote_basic_impl.h"
#include "cryptonote_config.h"
#include "cryptonote_core/blockchain.h"
#include "wallet/fee_bounds.h"

namespace
{
  std::uint64_t largest_reward(const std::uint8_t version)
  {
    std::uint64_t reward = 0;
    EXPECT_TRUE(cryptonote::get_block_reward(0, 1, 0, reward, version));
    return reward;
  }
}

TEST(wallet_fee_bounds, has_a_ceiling_for_every_fee_level)
{
  const std::vector<std::uint64_t> &bounds = tools::fee_bounds::max_fee_estimates();
  ASSERT_EQ(5u, bounds.size()); // the 2026 scaling has five levels, the 2021 scaling four
  for (std::size_t i = 0; i < bounds.size(); ++i)
  {
    EXPECT_GT(bounds[i], 0u);
    EXPECT_LT(bounds[i], std::numeric_limits<std::uint64_t>::max());
    // no level may cost more than a hundredth of a coin per byte
    EXPECT_LT(bounds[i], COIN / 100);
  }
}

TEST(wallet_fee_bounds, honest_2021_estimates_are_accepted)
{
  const std::uint64_t zone = CRYPTONOTE_BLOCK_GRANTED_FULL_REWARD_ZONE_V5;
  const std::uint64_t rewards[] = {largest_reward(HF_VERSION_2021_SCALING), 20 * COIN, 10 * COIN, 600000000000};
  const std::uint64_t medians[] = {zone, zone + 1, 2 * zone, 10 * zone, 50 * zone};
  for (const std::uint64_t reward : rewards)
  {
    for (const std::uint64_t Mlw : medians)
    {
      for (const std::uint64_t Msw : medians)
      {
        // as in Blockchain::get_dynamic_base_fee_estimate
        const std::uint64_t Mnw = std::min(std::max(Msw, Mlw), 50 * Mlw);
        std::vector<std::uint64_t> fees;
        cryptonote::Blockchain::get_dynamic_base_fee_estimate_2021_scaling(reward, Mnw, Mlw, fees);
        EXPECT_TRUE(tools::fee_bounds::fees_within_bounds(fees)) << "reward " << reward << " Mnw " << Mnw << " Mlw " << Mlw;
      }
    }
  }
}

TEST(wallet_fee_bounds, honest_2026_estimates_are_accepted)
{
  const std::uint64_t zone = CRYPTONOTE_BLOCK_GRANTED_FULL_REWARD_ZONE_V17;
  const std::uint64_t rewards[] = {largest_reward(HF_VERSION_2026_SCALING), 20 * COIN, 10 * COIN, 600000000000};
  const std::uint64_t medians[] = {0, zone, zone + 1, 2 * zone, 10 * zone};
  for (const std::uint64_t reward : rewards)
  {
    for (const std::uint64_t Mlw : medians)
    {
      std::vector<std::uint64_t> fees;
      cryptonote::Blockchain::get_dynamic_base_fee_estimate_2026_scaling(reward, Mlw, fees);
      EXPECT_TRUE(tools::fee_bounds::fees_within_bounds(fees)) << "reward " << reward << " Mlw " << Mlw;
    }
  }
}

TEST(wallet_fee_bounds, inflated_estimates_are_refused)
{
  const std::vector<std::uint64_t> &bounds = tools::fee_bounds::max_fee_estimates();

  // exactly at the ceiling is still accepted, one atomic unit above is not
  std::vector<std::uint64_t> fees = bounds;
  EXPECT_TRUE(tools::fee_bounds::fees_within_bounds(fees));
  for (std::size_t i = 0; i < fees.size(); ++i)
  {
    std::vector<std::uint64_t> inflated = bounds;
    inflated[i] += 1;
    EXPECT_FALSE(tools::fee_bounds::fees_within_bounds(inflated)) << "level " << i;
  }

  // a daemon asking for a whole coin per byte, or the largest possible number
  EXPECT_FALSE(tools::fee_bounds::fees_within_bounds({COIN}));
  EXPECT_FALSE(tools::fee_bounds::fees_within_bounds({std::numeric_limits<std::uint64_t>::max()}));
  EXPECT_FALSE(tools::fee_bounds::fees_within_bounds({bounds[0], bounds[1], bounds[2], COIN}));

  // malformed replies
  EXPECT_FALSE(tools::fee_bounds::fees_within_bounds({}));
  EXPECT_FALSE(tools::fee_bounds::fees_within_bounds({1, 1, 1, 1, 1, 1}));
}

TEST(wallet_fee_bounds, quantization_mask)
{
  const std::uint64_t mask = cryptonote::Blockchain::get_fee_quantization_mask();
  EXPECT_EQ(mask, tools::fee_bounds::max_fee_quantization_mask());
  EXPECT_TRUE(tools::fee_bounds::quantization_mask_within_bounds(1));
  EXPECT_TRUE(tools::fee_bounds::quantization_mask_within_bounds(mask));
  EXPECT_FALSE(tools::fee_bounds::quantization_mask_within_bounds(0));
  EXPECT_FALSE(tools::fee_bounds::quantization_mask_within_bounds(mask + 1));
  EXPECT_FALSE(tools::fee_bounds::quantization_mask_within_bounds(COIN));
  EXPECT_FALSE(tools::fee_bounds::quantization_mask_within_bounds(std::numeric_limits<std::uint64_t>::max()));
}
