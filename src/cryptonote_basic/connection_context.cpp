// Copyright (c) 2020-2024, The Monero Project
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

#include "connection_context.h"

#include <algorithm>
#include <boost/optional/optional.hpp>

namespace cryptonote
{
  void cryptonote_connection_context::set_state_normal()
  {
    m_state = state_normal;
    m_expected_heights_start = 0;
    m_needed_objects.clear();
    m_needed_objects.shrink_to_fit();
    m_expected_heights.clear();
    m_expected_heights.shrink_to_fit();
    m_requested_objects.clear();
  }

  boost::optional<crypto::hash> cryptonote_connection_context::get_expected_hash(const uint64_t height) const
  {
    const auto difference = height - m_expected_heights_start;
    if (height < m_expected_heights_start || m_expected_heights.size() <= difference)
      return boost::none;
    return m_expected_heights[difference];
  }

  std::size_t cryptonote_connection_context::take_tx_pool_hash_budget(const std::size_t wanted, const std::chrono::steady_clock::time_point now)
  {
    if (m_tx_pool_hash_budget_refilled == std::chrono::steady_clock::time_point{} || now < m_tx_pool_hash_budget_refilled)
    {
      // first use, or the clock went backwards: start counting from here
      m_tx_pool_hash_budget_refilled = now;
    }
    else
    {
      const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - m_tx_pool_hash_budget_refilled).count();
      if (elapsed > 0)
      {
        const std::uint64_t seconds_to_full = TX_POOL_HASH_BUDGET_BURST / TX_POOL_HASH_BUDGET_REFILL_PER_SECOND;
        if (static_cast<std::uint64_t>(elapsed) >= seconds_to_full)
          m_tx_pool_hash_budget = TX_POOL_HASH_BUDGET_BURST;
        else
          m_tx_pool_hash_budget = std::min<std::size_t>(TX_POOL_HASH_BUDGET_BURST,
            m_tx_pool_hash_budget + static_cast<std::size_t>(elapsed) * TX_POOL_HASH_BUDGET_REFILL_PER_SECOND);
        m_tx_pool_hash_budget_refilled += std::chrono::seconds{elapsed};
      }
    }

    const std::size_t granted = std::min(wanted, m_tx_pool_hash_budget);
    m_tx_pool_hash_budget -= granted;
    return granted;
  }

  bool cryptonote_connection_context::consume_tx_pool_response_budget(const std::size_t bytes, const std::chrono::steady_clock::time_point now)
  {
    if (m_tx_pool_response_budget_refilled == std::chrono::steady_clock::time_point{} || now < m_tx_pool_response_budget_refilled)
    {
      // First use, or the clock went backwards: start counting from here.
      m_tx_pool_response_budget_refilled = now;
    }
    else
    {
      const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - m_tx_pool_response_budget_refilled).count();
      if (elapsed > 0)
      {
        const std::uint64_t seconds_to_full = TX_POOL_RESPONSE_BUDGET_BURST / TX_POOL_RESPONSE_BUDGET_REFILL_PER_SECOND;
        if (static_cast<std::uint64_t>(elapsed) >= seconds_to_full)
          m_tx_pool_response_budget = TX_POOL_RESPONSE_BUDGET_BURST;
        else
          m_tx_pool_response_budget = std::min<std::size_t>(TX_POOL_RESPONSE_BUDGET_BURST,
            m_tx_pool_response_budget + static_cast<std::size_t>(elapsed) * TX_POOL_RESPONSE_BUDGET_REFILL_PER_SECOND);
        m_tx_pool_response_budget_refilled += std::chrono::seconds{elapsed};
      }
    }

    if (bytes > m_tx_pool_response_budget)
      return false;
    m_tx_pool_response_budget -= bytes;
    return true;
  }
} // cryptonote
