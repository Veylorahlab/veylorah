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
#include <memory>

#include "net/abstract_http_client.h"
#include "wallet/wallet2.h"

namespace
{
  // records the response limit the wallet sets on its daemon connection
  class recording_http_client final : public epee::net_utils::http::abstract_http_client
  {
  public:
    explicit recording_http_client(uint64_t &limit) : m_limit(limit) {}
    void set_server(std::string, std::string, boost::optional<epee::net_utils::http::login>, epee::net_utils::ssl_options_t) override {}
    void set_auto_connect(bool) override {}
    void set_max_response_body_size(uint64_t max_bytes) override { m_limit = max_bytes; }
    bool connect(std::chrono::milliseconds) override { return false; }
    bool disconnect() override { return true; }
    bool is_connected(bool *ssl = NULL) override { return false; }
    bool invoke(const boost::string_ref, const boost::string_ref, const boost::string_ref, std::chrono::milliseconds, const epee::net_utils::http::http_response_info** = NULL, const epee::net_utils::http::fields_list& = epee::net_utils::http::fields_list()) override { return false; }
    bool invoke_get(const boost::string_ref, std::chrono::milliseconds, const std::string& = std::string(), const epee::net_utils::http::http_response_info** = NULL, const epee::net_utils::http::fields_list& = epee::net_utils::http::fields_list()) override { return false; }
    uint64_t get_bytes_sent() const override { return 0; }
    uint64_t get_bytes_received() const override { return 0; }
  private:
    uint64_t &m_limit;
  };

  class recording_factory final : public epee::net_utils::http::http_client_factory
  {
  public:
    explicit recording_factory(uint64_t &limit) : m_limit(limit) {}
    std::unique_ptr<epee::net_utils::http::abstract_http_client> create() override { return std::unique_ptr<epee::net_utils::http::abstract_http_client>(new recording_http_client(m_limit)); }
  private:
    uint64_t &m_limit;
  };
}

TEST(wallet_daemon_limits, response_body_limit_fits_block_sync)
{
  // a getblocks.bin reply carries up to about 100 MB of block data plus indices and pool
  // transactions, so the limit must leave room for that, but stay far below a gigabyte
  constexpr uint64_t block_sync_data = 100 * 1024 * 1024;
  EXPECT_GE(tools::wallet2::daemon_max_response_body_size, block_sync_data * 2);
  EXPECT_LE(tools::wallet2::daemon_max_response_body_size, (uint64_t)256 * 1024 * 1024);
}

TEST(wallet_daemon_limits, wallet_applies_response_body_limit)
{
  uint64_t limit = 0;
  tools::wallet2 wallet(cryptonote::MAINNET, 1, true, std::unique_ptr<epee::net_utils::http::http_client_factory>(new recording_factory(limit)));
  EXPECT_EQ(tools::wallet2::daemon_max_response_body_size, limit);
}
