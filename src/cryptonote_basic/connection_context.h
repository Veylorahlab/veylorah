// Copyright (c) 2014-2024, The Monero Project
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
// 
// Parts of this file are originally copyright (c) 2012-2013 The Cryptonote developers
// Parts of this file are originally copyright (c) 2006-2013, Andrey N. Sabelnikov, www.sabelnikov.net

#pragma once
#include <unordered_set>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <shared_mutex>
#include <boost/date_time/posix_time/posix_time.hpp>
#include <boost/optional/optional_fwd.hpp>
#include "crypto/hash.h"
#include "cryptonote_protocol/cryptonote_protocol_defs.h"
#include "net/net_utils_base.h"
#include "p2p/p2p_protocol_defs.h"
#include "syncobj.h"

namespace cryptonote
{
  // Transaction-hash announcements (NOTIFY_TX_POOL_HASH) cost a pool lookup and a
  // blockchain lookup per hash. Each connection gets an allowance of hashes it may
  // have looked up: a burst, refilled at a steady rate.
  constexpr std::size_t TX_POOL_HASH_BUDGET_BURST = 4096;
  constexpr std::size_t TX_POOL_HASH_BUDGET_REFILL_PER_SECOND = 64;
  // Transaction-pool responses are attacker-triggered and may contain large blobs.
  // Bound both one response and the sustained response cost of each connection.
  // The base charge covers serialization overhead and the mandatory 1 KiB padding.
  constexpr std::size_t TX_POOL_RESPONSE_MAX_BYTES = 1024 * 1024;
  constexpr std::size_t TX_POOL_RESPONSE_BASE_BYTES = 1024;
  constexpr std::size_t TX_POOL_RESPONSE_BUDGET_BURST = TX_POOL_RESPONSE_MAX_BYTES;
  constexpr std::size_t TX_POOL_RESPONSE_BUDGET_REFILL_PER_SECOND = 64 * 1024;
  // Announcing a transaction that is already in the chain is normal now and then
  // (a block has just arrived). A connection is only treated as abusive once it has
  // announced this many such hashes and they make up at least nine in ten of all the
  // hashes it has had looked up.
  constexpr std::uint64_t TX_POOL_HASH_CHAIN_KNOWN_LIMIT = 2048;

  //! \return True iff a connection with these running totals should be dropped.
  constexpr bool tx_pool_hash_announcements_abusive(const std::uint64_t looked_up, const std::uint64_t already_in_chain) noexcept
  {
    return already_in_chain >= TX_POOL_HASH_CHAIN_KNOWN_LIMIT && already_in_chain * 10 >= looked_up * 9;
  }

  //! \return Maximum number of bytes permissible for `command`.
  constexpr std::size_t get_command_max_bytes(const int command) noexcept
  {
    switch (command)
    {
    case nodetool::COMMAND_HANDSHAKE_T<cryptonote::CORE_SYNC_DATA>::ID:
      return 65536;
    case nodetool::COMMAND_TIMED_SYNC_T<cryptonote::CORE_SYNC_DATA>::ID:
      return 65536;
    case nodetool::COMMAND_PING::ID:
      return 4096;
    case nodetool::COMMAND_REQUEST_SUPPORT_FLAGS::ID:
      return 4096;
    case cryptonote::NOTIFY_NEW_BLOCK::ID:
      return 1024 * 1024 * 128; // 128 MB (max packet is a bit less than 100 MB though)
    case cryptonote::NOTIFY_NEW_TRANSACTIONS::ID:
      return 1024 * 1024 * 128; // 128 MB (max packet is a bit less than 100 MB though)
    case cryptonote::NOTIFY_REQUEST_GET_OBJECTS::ID:
      return 1024 * 1024 * 2; // 2 MB
    case cryptonote::NOTIFY_RESPONSE_GET_OBJECTS::ID:
      return 1024 * 1024 * 128; // 128 MB (max packet is a bit less than 100 MB though)
    case cryptonote::NOTIFY_REQUEST_CHAIN::ID:
      return 512 * 1024; // 512 kB
    case cryptonote::NOTIFY_RESPONSE_CHAIN_ENTRY::ID:
      return 1024 * 1024 * 4; // 4 MB
    case cryptonote::NOTIFY_NEW_FLUFFY_BLOCK::ID:
      return 1024 * 1024 * 128; // 128 MB (max packet is a bit less than 100 MB though, fluffy blocks can be full)
    case cryptonote::NOTIFY_REQUEST_FLUFFY_MISSING_TX::ID:
      return 1024 * 1024; // 1 MB
    case cryptonote::NOTIFY_GET_TXPOOL_COMPLEMENT::ID:
      return 1024 * 1024 * 4; // 4 MB
    case cryptonote::NOTIFY_TX_POOL_HASH::ID:
      return 1024 * 1024 * 2; // 2 MB
    case cryptonote::NOTIFY_REQUEST_TX_POOL_TXS::ID:
      return 1024 * 1024 * 2; // 2 MB
    default:
      break;
    };
    return std::numeric_limits<size_t>::max();
  }

  struct cryptonote_connection_context: public epee::net_utils::connection_context_base
  {
    cryptonote_connection_context(): m_state(state_before_handshake), m_remote_blockchain_height(0), m_last_response_height(0),
        m_expected_heights_start(0), m_last_request_time(boost::date_time::not_a_date_time), m_callback_request_count(0),
        m_last_known_hash(crypto::null_hash), m_pruning_seed(0), m_rpc_port(0), m_rpc_credits_per_hash(0), m_anchor(false), m_score(0),
        m_expect_response(0), m_expect_height(0), m_num_requested(0) {}

    enum state
    {
      state_before_handshake = 0, //default state
      state_synchronizing,
      state_standby,
      state_normal
    };

    /*
      This class was originally from the EPEE module. It is identical in function to std::atomic<uint32_t> except
      that it has copy-construction and copy-assignment defined, which means that earlier devs didn't have to write
      custom copy-constructors and copy-assignment operators for the outer class, cryptonote_connection_context.
      cryptonote_connection_context should probably be refactored because it is both trying to be POD-like while
      also (very loosely) controlling access to its atomic members.
    */
    class copyable_atomic: public std::atomic<uint32_t>
    {
    public:
      copyable_atomic()
      {};
      copyable_atomic(uint32_t value)
      { store(value); }
      copyable_atomic(const copyable_atomic& a):std::atomic<uint32_t>(a.load())
      {}
      copyable_atomic& operator= (const copyable_atomic& a)
      {
        store(a.load());
        return *this;
      }
      uint32_t operator++()
      {
        return std::atomic<uint32_t>::operator++();
      }
      uint32_t operator++(int fake)
      {
        return std::atomic<uint32_t>::operator++(fake);
      }
    };

    static constexpr int handshake_command() noexcept { return 1001; }
    bool handshake_complete() const noexcept { return m_state != state_before_handshake; }

    //! Use this instead of `m_state = state_normal`.
    void set_state_normal();

    boost::optional<crypto::hash> get_expected_hash(uint64_t height) const;

    /*! Take up to `wanted` hash lookups from this connection's allowance.
        \return How many lookups are granted, never more than `wanted`. */
    std::size_t take_tx_pool_hash_budget(std::size_t wanted,
      std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

    /*! Charge bytes against this connection's transaction-pool response allowance.
        A failed charge leaves the available allowance unchanged. */
    bool consume_tx_pool_response_budget(std::size_t bytes,
      std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());

    //! Accept only the nonzero, increasing nonces generated by request_manager.
    bool accept_tx_pool_request_nonce(const std::uint64_t nonce) noexcept
    {
      if (nonce == 0 || nonce <= m_last_tx_pool_request_nonce)
        return false;
      m_last_tx_pool_request_nonce = nonce;
      return true;
    }

    state m_state;
    std::vector<std::pair<crypto::hash, uint64_t>> m_needed_objects;
    std::vector<crypto::hash> m_expected_heights;
    std::unordered_set<crypto::hash> m_requested_objects;
    uint64_t m_remote_blockchain_height;
    uint64_t m_last_response_height;
    uint64_t m_expected_heights_start;
    boost::posix_time::ptime m_last_request_time;
    copyable_atomic m_callback_request_count; //in debug purpose: problem with double callback rise
    crypto::hash m_last_known_hash;
    uint32_t m_pruning_seed;
    uint16_t m_rpc_port;
    uint32_t m_rpc_credits_per_hash;
    bool m_anchor;
    int32_t m_score;
    int m_expect_response;
    uint64_t m_expect_height;
    size_t m_num_requested;
    copyable_atomic m_new_stripe_notification{0};
    copyable_atomic m_idle_peer_notification{0};
    std::size_t m_tx_pool_hash_budget{TX_POOL_HASH_BUDGET_BURST};
    std::chrono::steady_clock::time_point m_tx_pool_hash_budget_refilled{};
    std::uint64_t m_tx_pool_hashes_looked_up{0};
    std::uint64_t m_tx_pool_hashes_already_in_chain{0};
    std::size_t m_tx_pool_response_budget{TX_POOL_RESPONSE_BUDGET_BURST};
    std::chrono::steady_clock::time_point m_tx_pool_response_budget_refilled{};
    std::uint64_t m_last_tx_pool_request_nonce{0};
    // set once this peer has sent a chain entry anchored to a block we already have; until
    // then its claimed height stays local to this connection and never drives the sync target
    bool m_sync_height_proven{false};
    // when this peer last had a txpool complement request served
    bool m_txpool_complement_served{false};
    std::chrono::steady_clock::time_point m_last_txpool_complement{};
  };

  inline std::string get_protocol_state_string(cryptonote_connection_context::state s)
  {
    switch (s)
    {
    case cryptonote_connection_context::state_before_handshake:
      return "before_handshake";
    case cryptonote_connection_context::state_synchronizing:
      return "synchronizing";
    case cryptonote_connection_context::state_standby:
      return "standby";
    case cryptonote_connection_context::state_normal:
      return "normal";
    default:
      return "unknown";
    }    
  }

  inline char get_protocol_state_char(cryptonote_connection_context::state s)
  {
    switch (s)
    {
    case cryptonote_connection_context::state_before_handshake:
      return 'h';
    case cryptonote_connection_context::state_synchronizing:
      return 's';
    case cryptonote_connection_context::state_standby:
      return 'w';
    case cryptonote_connection_context::state_normal:
      return 'n';
    default:
      return 'u';
    }
  }

}
