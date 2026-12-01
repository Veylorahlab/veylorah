// Copyright (c) 2016-2024, The Monero Project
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

#include <cstdint>
#include <string>

#include "gtest/gtest.h"

#include "byte_slice.h"
#include "net/http_server_handlers_map2.h"
#include "rpc/core_rpc_server_commands_defs.h"
#include "span.h"
#include "storages/portable_storage_template_helper.h"

namespace
{
  // a get_outs.bin request body asking for `count` outputs
  std::string get_outs_request(const std::size_t count)
  {
    cryptonote::COMMAND_RPC_GET_OUTPUTS_BIN::request req{};
    req.outputs.resize(count);
    for (std::size_t i = 0; i < count; ++i)
      req.outputs[i].index = i;
    epee::byte_slice blob;
    EXPECT_TRUE(epee::serialization::store_t_to_binary(req, blob));
    return std::string(reinterpret_cast<const char*>(blob.data()), blob.size());
  }

  // parse the way the daemon's binary HTTP routes do
  bool server_accepts(const std::string& body, std::size_t* outputs = nullptr)
  {
    cryptonote::COMMAND_RPC_GET_OUTPUTS_BIN::request req{};
    const bool ok = epee::serialization::load_t_from_binary(
      req, epee::strspan<std::uint8_t>(body), &epee::net_utils::default_http_bin_server_limits);
    if (ok && outputs)
      *outputs = req.outputs.size();
    return ok;
  }
}

TEST(http_bin_request_limits, valid_requests_are_accepted)
{
  std::size_t outputs = 0;
  EXPECT_TRUE(server_accepts(get_outs_request(0), &outputs));
  EXPECT_EQ(0u, outputs);
  // the most a restricted server allows
  EXPECT_TRUE(server_accepts(get_outs_request(5000), &outputs));
  EXPECT_EQ(5000u, outputs);
  // a larger request from a local wallet
  EXPECT_TRUE(server_accepts(get_outs_request(20000), &outputs));
  EXPECT_EQ(20000u, outputs);
}

TEST(http_bin_request_limits, oversized_structure_is_refused)
{
  EXPECT_FALSE(server_accepts(get_outs_request(40000)));
  // the same body is readable without a budget, so it is the budget that refuses it
  cryptonote::COMMAND_RPC_GET_OUTPUTS_BIN::request req{};
  EXPECT_TRUE(epee::serialization::load_t_from_binary(req, epee::strspan<std::uint8_t>(get_outs_request(40000))));
}
