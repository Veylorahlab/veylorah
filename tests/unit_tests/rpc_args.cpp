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
#include <boost/program_options.hpp>
#include <fstream>
#include <string>
#include <vector>

#include "gtest/gtest.h"
#include "rpc/rpc_args.h"

namespace
{
  boost::program_options::variables_map make_rpc_options(const std::vector<std::string>& args)
  {
    boost::program_options::options_description desc;
    cryptonote::rpc_args::init_options(desc);

    boost::program_options::variables_map vm;
    boost::program_options::store(
      boost::program_options::command_line_parser(args).options(desc).run(),
      vm
    );
    boost::program_options::notify(vm);
    return vm;
  }

  // the way the wallet RPC server processes its options
  bool wallet_rpc_accepts(const std::vector<std::string>& args)
  {
    const auto vm = make_rpc_options(args);
    return static_cast<bool>(cryptonote::rpc_args::process(
      vm, false, cryptonote::rpc_args::external_bind_policy::require_ssl));
  }
}

TEST(rpc_args, wallet_loopback_bind_allows_tls_autodetect)
{
  EXPECT_TRUE(wallet_rpc_accepts({}));
  EXPECT_TRUE(wallet_rpc_accepts({"--rpc-bind-ip=127.0.0.1", "--rpc-ssl=disabled"}));
}

TEST(rpc_args, wallet_external_ipv4_bind_rejects_tls_autodetect)
{
  EXPECT_FALSE(wallet_rpc_accepts({"--rpc-bind-ip=192.0.2.1", "--confirm-external-bind"}));
  EXPECT_FALSE(wallet_rpc_accepts({"--rpc-bind-ip=0.0.0.0", "--confirm-external-bind"}));
}

TEST(rpc_args, wallet_external_bind_rejects_disabled_tls)
{
  EXPECT_FALSE(wallet_rpc_accepts({"--rpc-bind-ip=192.0.2.1", "--confirm-external-bind", "--rpc-ssl=disabled"}));
  EXPECT_FALSE(wallet_rpc_accepts({
    "--rpc-bind-ipv6-address=2001:db8::1", "--rpc-use-ipv6", "--confirm-external-bind", "--rpc-ssl=disabled"}));
}

TEST(rpc_args, wallet_unused_external_ipv6_address_allows_tls_autodetect)
{
  // without --rpc-use-ipv6 nothing listens on the IPv6 address
  EXPECT_TRUE(wallet_rpc_accepts({"--rpc-bind-ipv6-address=2001:db8::1", "--confirm-external-bind"}));
}

TEST(rpc_args, wallet_external_bind_allows_forced_tls)
{
  EXPECT_TRUE(wallet_rpc_accepts({"--rpc-bind-ip=192.0.2.1", "--confirm-external-bind", "--rpc-ssl=enabled"}));
  EXPECT_TRUE(wallet_rpc_accepts({
    "--rpc-bind-ipv6-address=2001:db8::1", "--rpc-use-ipv6", "--confirm-external-bind", "--rpc-ssl=enabled"}));
}

TEST(rpc_args, wallet_external_bind_still_needs_confirmation)
{
  EXPECT_FALSE(wallet_rpc_accepts({"--rpc-bind-ip=192.0.2.1", "--rpc-ssl=enabled"}));
}

TEST(rpc_args, daemon_external_bind_keeps_tls_autodetect)
{
  // the daemon and other callers use the default policy
  const auto vm = make_rpc_options({"--rpc-bind-ip=192.0.2.1", "--confirm-external-bind"});
  EXPECT_TRUE(static_cast<bool>(cryptonote::rpc_args::process(vm)));
}

namespace
{
  struct login_file
  {
    explicit login_file(const std::string& contents, const bool private_file = true)
      : path((boost::filesystem::temp_directory_path() / boost::filesystem::unique_path()).string())
    {
      { std::ofstream out(path, std::ios::binary); out << contents; }
      boost::filesystem::permissions(path, private_file
        ? boost::filesystem::owner_read | boost::filesystem::owner_write
        : boost::filesystem::owner_read | boost::filesystem::owner_write | boost::filesystem::group_read | boost::filesystem::others_read);
    }
    ~login_file() { boost::system::error_code ec; boost::filesystem::remove(path, ec); }
    const std::string path;
  };
}

TEST(rpc_args, login_file_is_read)
{
  const login_file file("alice:correct horse\n");
  const auto config = cryptonote::rpc_args::process(make_rpc_options({"--rpc-login-file=" + file.path}));
  ASSERT_TRUE(static_cast<bool>(config));
  ASSERT_TRUE(static_cast<bool>(config->login));
  EXPECT_EQ("alice", config->login->username);
  const epee::wipeable_string& password = config->login->password.password();
  EXPECT_EQ("correct horse", std::string(password.data(), password.size()));
}

TEST(rpc_args, login_on_command_line_still_works)
{
  const auto config = cryptonote::rpc_args::process(make_rpc_options({"--rpc-login=bob:secret"}));
  ASSERT_TRUE(static_cast<bool>(config));
  ASSERT_TRUE(static_cast<bool>(config->login));
  EXPECT_EQ("bob", config->login->username);
}

TEST(rpc_args, login_file_and_command_line_login_conflict)
{
  const login_file file("alice:pw\n");
  EXPECT_FALSE(static_cast<bool>(cryptonote::rpc_args::process(
    make_rpc_options({"--rpc-login-file=" + file.path, "--rpc-login=bob:secret"}))));
}

TEST(rpc_args, bad_login_files_are_refused)
{
  EXPECT_FALSE(static_cast<bool>(cryptonote::rpc_args::process(make_rpc_options({"--rpc-login-file=/nonexistent/login"}))));
  for (const char* contents : {"", "no-colon\n", ":nouser\n", "a:b\nc:d\n"})
  {
    const login_file file(contents);
    EXPECT_FALSE(static_cast<bool>(cryptonote::rpc_args::process(make_rpc_options({"--rpc-login-file=" + file.path})))) << contents;
  }
  const login_file huge("u:" + std::string(5000, 'p'));
  EXPECT_FALSE(static_cast<bool>(cryptonote::rpc_args::process(make_rpc_options({"--rpc-login-file=" + huge.path}))));
#ifndef _WIN32
  // readable by other users
  const login_file shared("alice:pw\n", false);
  EXPECT_FALSE(static_cast<bool>(cryptonote::rpc_args::process(make_rpc_options({"--rpc-login-file=" + shared.path}))));
#endif
}
