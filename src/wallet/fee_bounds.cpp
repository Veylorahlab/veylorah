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

#include "fee_bounds.h"

#include <algorithm>
#include <limits>

#include "cryptonote_basic/cryptonote_basic_impl.h"
#include "cryptonote_config.h"
#include "cryptonote_core/blockchain.h"

namespace tools
{
namespace fee_bounds
{
  namespace
  {
    // Blockchain::get_dynamic_base_fee_estimate falls back to this reward if it
    // cannot compute one (BLOCK_REWARD_OVERESTIMATE in blockchain.cpp).
    constexpr std::uint64_t DAEMON_REWARD_FALLBACK = 10 * COIN;

    std::uint64_t max_base_reward(const std::uint8_t hf_version)
    {
      // No coins generated yet and a block inside the penalty-free zone: the largest
      // base reward the emission curve can pay.
      std::uint64_t reward = 0;
      if (!cryptonote::get_block_reward(0, 1, 0, reward, hf_version))
        reward = 0;
      return std::max(reward, DAEMON_REWARD_FALLBACK);
    }

    std::uint64_t with_margin(const std::uint64_t fee)
    {
      if (fee > std::numeric_limits<std::uint64_t>::max() / FEE_ESTIMATE_MARGIN)
        return std::numeric_limits<std::uint64_t>::max();
      return fee * FEE_ESTIMATE_MARGIN;
    }

    std::vector<std::uint64_t> compute_max_fee_estimates()
    {
      // 2021 scaling: both medians at their floor, the v5 penalty-free zone.
      std::vector<std::uint64_t> fees_2021;
      cryptonote::Blockchain::get_dynamic_base_fee_estimate_2021_scaling(
        max_base_reward(HF_VERSION_2021_SCALING),
        CRYPTONOTE_BLOCK_GRANTED_FULL_REWARD_ZONE_V5,
        CRYPTONOTE_BLOCK_GRANTED_FULL_REWARD_ZONE_V5,
        fees_2021);

      // 2026 scaling: the function floors the median at the v17 penalty-free zone.
      std::vector<std::uint64_t> fees_2026;
      cryptonote::Blockchain::get_dynamic_base_fee_estimate_2026_scaling(
        max_base_reward(HF_VERSION_2026_SCALING),
        0,
        fees_2026);

      std::vector<std::uint64_t> bounds(std::max(fees_2021.size(), fees_2026.size()), 0);
      for (std::size_t i = 0; i < bounds.size(); ++i)
      {
        if (i < fees_2021.size())
          bounds[i] = std::max(bounds[i], fees_2021[i]);
        if (i < fees_2026.size())
          bounds[i] = std::max(bounds[i], fees_2026[i]);
        bounds[i] = with_margin(bounds[i]);
      }
      return bounds;
    }
  }

  const std::vector<std::uint64_t>& max_fee_estimates()
  {
    static const std::vector<std::uint64_t> bounds = compute_max_fee_estimates();
    return bounds;
  }

  std::uint64_t max_fee_quantization_mask()
  {
    return cryptonote::Blockchain::get_fee_quantization_mask();
  }

  bool fees_within_bounds(const std::vector<std::uint64_t> &fees)
  {
    const std::vector<std::uint64_t> &bounds = max_fee_estimates();
    if (fees.empty() || fees.size() > bounds.size())
      return false;
    for (std::size_t i = 0; i < fees.size(); ++i)
    {
      if (fees[i] > bounds[i])
        return false;
    }
    return true;
  }

  bool quantization_mask_within_bounds(const std::uint64_t mask)
  {
    return mask != 0 && mask <= max_fee_quantization_mask();
  }
}
}
