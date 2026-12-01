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

#include <chrono>
#include <cstdint>

#include "cryptonote_basic/connection_context.h"

namespace
{
  std::chrono::steady_clock::time_point at(const std::int64_t seconds)
  {
    return std::chrono::steady_clock::time_point{std::chrono::seconds{seconds}};
  }
}

TEST(connection_context, tx_pool_hash_budget_burst_then_empty)
{
  cryptonote::cryptonote_connection_context context;

  // a whole burst is granted at once, and nothing after it in the same second
  EXPECT_EQ(cryptonote::TX_POOL_HASH_BUDGET_BURST, context.take_tx_pool_hash_budget(cryptonote::TX_POOL_HASH_BUDGET_BURST, at(100)));
  EXPECT_EQ(0u, context.take_tx_pool_hash_budget(1, at(100)));
  EXPECT_EQ(0u, context.take_tx_pool_hash_budget(1000, at(100)));
}

TEST(connection_context, tx_pool_hash_budget_grants_part_of_a_large_request)
{
  cryptonote::cryptonote_connection_context context;

  // a message longer than the allowance is served up to the allowance, not refused
  EXPECT_EQ(cryptonote::TX_POOL_HASH_BUDGET_BURST, context.take_tx_pool_hash_budget(60000, at(100)));

  cryptonote::cryptonote_connection_context other;
  EXPECT_EQ(100u, other.take_tx_pool_hash_budget(100, at(100)));
  EXPECT_EQ(cryptonote::TX_POOL_HASH_BUDGET_BURST - 100, other.take_tx_pool_hash_budget(60000, at(100)));
  EXPECT_EQ(0u, other.take_tx_pool_hash_budget(0, at(100)));
}

TEST(connection_context, tx_pool_hash_budget_refills)
{
  cryptonote::cryptonote_connection_context context;
  const std::size_t rate = cryptonote::TX_POOL_HASH_BUDGET_REFILL_PER_SECOND;

  ASSERT_EQ(cryptonote::TX_POOL_HASH_BUDGET_BURST, context.take_tx_pool_hash_budget(cryptonote::TX_POOL_HASH_BUDGET_BURST, at(100)));
  // one second later: one second's worth
  EXPECT_EQ(rate, context.take_tx_pool_hash_budget(60000, at(101)));
  // ten seconds later: ten seconds' worth
  EXPECT_EQ(10 * rate, context.take_tx_pool_hash_budget(60000, at(111)));
  // a long quiet period never gives more than one burst
  EXPECT_EQ(cryptonote::TX_POOL_HASH_BUDGET_BURST, context.take_tx_pool_hash_budget(60000, at(1000000)));
  EXPECT_EQ(0u, context.take_tx_pool_hash_budget(1, at(1000000)));
}

TEST(connection_context, tx_pool_hash_budget_survives_clock_going_backwards)
{
  cryptonote::cryptonote_connection_context context;

  ASSERT_EQ(cryptonote::TX_POOL_HASH_BUDGET_BURST, context.take_tx_pool_hash_budget(cryptonote::TX_POOL_HASH_BUDGET_BURST, at(100)));
  // an earlier time gives no refill and does not underflow
  EXPECT_EQ(0u, context.take_tx_pool_hash_budget(10, at(50)));
  // counting restarts from the earlier time
  EXPECT_EQ(cryptonote::TX_POOL_HASH_BUDGET_REFILL_PER_SECOND, context.take_tx_pool_hash_budget(60000, at(51)));
}

TEST(connection_context, tx_pool_response_budget_bounds_and_refills)
{
  cryptonote::cryptonote_connection_context context;
  const std::size_t burst = cryptonote::TX_POOL_RESPONSE_BUDGET_BURST;
  const std::size_t rate = cryptonote::TX_POOL_RESPONSE_BUDGET_REFILL_PER_SECOND;

  // An unaffordable response is rejected without consuming the initial allowance.
  EXPECT_FALSE(context.consume_tx_pool_response_budget(burst + 1, at(100)));
  EXPECT_TRUE(context.consume_tx_pool_response_budget(burst, at(100)));
  EXPECT_FALSE(context.consume_tx_pool_response_budget(1, at(100)));

  // Refill is steady and capped at one burst after a long quiet period.
  EXPECT_TRUE(context.consume_tx_pool_response_budget(rate, at(101)));
  EXPECT_FALSE(context.consume_tx_pool_response_budget(1, at(101)));
  EXPECT_TRUE(context.consume_tx_pool_response_budget(burst, at(1000000)));
  EXPECT_FALSE(context.consume_tx_pool_response_budget(1, at(1000000)));
}

TEST(connection_context, tx_pool_request_nonce_must_increase)
{
  cryptonote::cryptonote_connection_context context;

  EXPECT_FALSE(context.accept_tx_pool_request_nonce(0));
  EXPECT_TRUE(context.accept_tx_pool_request_nonce(1));
  EXPECT_FALSE(context.accept_tx_pool_request_nonce(1));
  EXPECT_FALSE(context.accept_tx_pool_request_nonce(0));
  EXPECT_TRUE(context.accept_tx_pool_request_nonce(2));
}

TEST(connection_context, tx_pool_hash_announcements_honest_peers_are_not_abusive)
{
  using cryptonote::tx_pool_hash_announcements_abusive;
  const std::uint64_t limit = cryptonote::TX_POOL_HASH_CHAIN_KNOWN_LIMIT;

  // nothing announced yet
  EXPECT_FALSE(tx_pool_hash_announcements_abusive(0, 0));
  // a block has just arrived and everything this peer announced is already in it:
  // far fewer than the limit, so never abusive on its own
  EXPECT_FALSE(tx_pool_hash_announcements_abusive(300, 300));
  EXPECT_FALSE(tx_pool_hash_announcements_abusive(limit - 1, limit - 1));
  // a busy, long-lived connection: a million announcements, one in a hundred already mined
  EXPECT_FALSE(tx_pool_hash_announcements_abusive(1000000, 10000));
  // even half already mined is not treated as abuse
  EXPECT_FALSE(tx_pool_hash_announcements_abusive(100000, 50000));
  EXPECT_FALSE(tx_pool_hash_announcements_abusive(10 * limit, 8 * limit));
}

TEST(connection_context, tx_pool_hash_announcements_chain_only_peer_is_abusive)
{
  using cryptonote::tx_pool_hash_announcements_abusive;
  const std::uint64_t limit = cryptonote::TX_POOL_HASH_CHAIN_KNOWN_LIMIT;

  // only hashes that are already in the chain, at and past the limit
  EXPECT_TRUE(tx_pool_hash_announcements_abusive(limit, limit));
  EXPECT_TRUE(tx_pool_hash_announcements_abusive(4 * limit, 4 * limit));
  // nine in ten is the boundary
  EXPECT_TRUE(tx_pool_hash_announcements_abusive(10 * limit, 9 * limit));
  EXPECT_FALSE(tx_pool_hash_announcements_abusive(10 * limit, 9 * limit - 1));
  // the first burst alone is enough to identify such a peer
  EXPECT_GE(cryptonote::TX_POOL_HASH_BUDGET_BURST, limit);
}
