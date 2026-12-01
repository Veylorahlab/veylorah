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

#include <boost/filesystem.hpp>
#include <cstdint>
#include <string>
#include <vector>

#include "gtest/gtest.h"

#include "cryptonote_basic/account.h"
#include "cryptonote_basic/cryptonote_format_utils.h"
#include "cryptonote_core/cryptonote_tx_utils.h"
#include "file_io_utils.h"
#include "hex.h"
#include "misc_log_ex.h"
#include "ringct/rctTypes.h"
#include "span.h"
#include "string_tools.h"

// Building a version 1 transaction logs it in the "construct_tx" category. That log may hold what
// is public in the transaction, never the input's one-time secret key or which ring member is real.
TEST(tx_construction_logging, legacy_tx_logs_no_input_secret)
{
  using namespace cryptonote;

  account_base sender;
  sender.generate();
  account_base receiver;
  receiver.generate();
  const account_keys &keys = sender.get_keys();

  // an output owned by the sender: P = Hs(a*R, 0)*G + B
  const keypair source_tx_key = keypair::generate(hw::get_device("default"));
  crypto::key_derivation derivation;
  ASSERT_TRUE(crypto::generate_key_derivation(source_tx_key.pub, keys.m_view_secret_key, derivation));
  crypto::public_key output_key;
  ASSERT_TRUE(crypto::derive_public_key(derivation, 0, keys.m_account_address.m_spend_public_key, output_key));
  crypto::secret_key output_secret;
  crypto::derive_secret_key(derivation, 0, keys.m_spend_secret_key, output_secret);

  const uint64_t amount = 1000000000000;
  std::vector<tx_source_entry> sources(1);
  tx_source_entry &source = sources.back();
  source.amount = amount;
  source.rct = false;
  source.real_out_tx_key = source_tx_key.pub;
  source.real_output_in_tx_index = 0;
  source.real_output = 0;
  source.outputs.push_back({0, rct::ctkey{rct::pk2rct(output_key), rct::identity()}});

  const std::vector<tx_destination_entry> destinations{
    tx_destination_entry(amount / 2, receiver.get_keys().m_account_address, false)};

  const std::string log_filename =
    (boost::filesystem::temp_directory_path() / boost::filesystem::unique_path()).string();
  mlog_configure(log_filename, false, 0);
  mlog_set_log("*:FATAL,construct_tx:INFO");
  transaction tx;
  const bool built = construct_tx(keys, sources, destinations, keys.m_account_address, {}, tx);
  std::string str;
  const bool loaded = epee::file_io_utils::load_file_to_string(log_filename, str);
  mlog_set_log("0");
#ifndef _WIN32
  boost::filesystem::remove(log_filename); // Windows keeps the file open
#endif

  ASSERT_TRUE(built);
  ASSERT_TRUE(loaded);
  ASSERT_EQ(tx.version, 1u);

  // the transaction and its public ring data are still logged
  EXPECT_NE(str.find("transaction_created:"), std::string::npos);
  EXPECT_NE(str.find(epee::string_tools::pod_to_hex(get_transaction_hash(tx))), std::string::npos);
  EXPECT_NE(str.find("pub_keys:"), std::string::npos);
  EXPECT_NE(str.find("signatures:"), std::string::npos);
  EXPECT_NE(str.find("prefix_hash:"), std::string::npos);

  // the secret that authorises the spend, and the real ring position, are not
  const std::string secret_hex = epee::to_hex::string(
    epee::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(&output_secret), sizeof(output_secret)));
  EXPECT_EQ(str.find(secret_hex), std::string::npos);
  EXPECT_EQ(str.find("in_ephemeral_key"), std::string::npos);
  EXPECT_EQ(str.find("real_output"), std::string::npos);
}
