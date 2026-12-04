// Copyright (c) 2026, The Veylorah Project

#include "gtest/gtest.h"

#include "net/http_host_check.h"

using namespace epee::net_utils::http;

TEST(http_host_check, host_name_of)
{
  EXPECT_EQ("127.0.0.1", host_name_of("127.0.0.1:58081"));
  EXPECT_EQ("localhost", host_name_of("LocalHost:58081"));
  EXPECT_EQ("localhost", host_name_of("localhost."));
  EXPECT_EQ("::1", host_name_of("[::1]:58081"));
  EXPECT_EQ("node.example", host_name_of("https://Node.Example:443"));
  EXPECT_EQ("", host_name_of("[::1"));
  EXPECT_EQ("", host_name_of("::1"));              // IPv6 without brackets is not host:port
  EXPECT_EQ("", host_name_of("local host"));
  EXPECT_EQ("", host_name_of("user@localhost"));
  EXPECT_EQ("", host_name_of(""));
}

TEST(http_host_check, names_for_this_machine_are_local)
{
  EXPECT_TRUE(is_local_host_header("127.0.0.1"));
  EXPECT_TRUE(is_local_host_header("127.0.0.1:58081"));
  EXPECT_TRUE(is_local_host_header("127.8.9.10:1"));
  EXPECT_TRUE(is_local_host_header("localhost:58081"));
  EXPECT_TRUE(is_local_host_header("LOCALHOST"));
  EXPECT_TRUE(is_local_host_header("[::1]:58081"));
}

TEST(http_host_check, other_names_are_not_local)
{
  EXPECT_FALSE(is_local_host_header("evil.example:58081"));
  EXPECT_FALSE(is_local_host_header("127.0.0.1.evil.example"));
  EXPECT_FALSE(is_local_host_header("localhost.evil.example"));
  EXPECT_FALSE(is_local_host_header("evil-localhost"));
  EXPECT_FALSE(is_local_host_header("192.168.1.10:58081"));
  EXPECT_FALSE(is_local_host_header("[2001:db8::1]:58081"));
  EXPECT_FALSE(is_local_host_header("0.0.0.0"));
  EXPECT_FALSE(is_local_host_header(""));
}

TEST(http_host_check, foreign_host_is_refused)
{
  const std::vector<std::string> none;
  EXPECT_TRUE(is_foreign_host_request("evil.example:58081", none));
  EXPECT_TRUE(is_foreign_host_request("127.0.0.1.evil.example", none));
  EXPECT_TRUE(is_foreign_host_request("192.168.1.10", none));
  EXPECT_TRUE(is_foreign_host_request("not a host", none));
}

TEST(http_host_check, local_and_headerless_requests_are_accepted)
{
  const std::vector<std::string> none;
  EXPECT_FALSE(is_foreign_host_request("127.0.0.1:58081", none));
  EXPECT_FALSE(is_foreign_host_request("localhost:58081", none));
  EXPECT_FALSE(is_foreign_host_request("[::1]:58081", none));
  // tools that send no Host header at all
  EXPECT_FALSE(is_foreign_host_request("", none));
}

TEST(http_host_check, operator_can_allow_a_host)
{
  const std::vector<std::string> origins{"https://node.example", "http://abc.onion:58081"};
  EXPECT_FALSE(is_foreign_host_request("node.example", origins));
  EXPECT_FALSE(is_foreign_host_request("NODE.example:443", origins));
  EXPECT_FALSE(is_foreign_host_request("abc.onion:58081", origins));
  EXPECT_TRUE(is_foreign_host_request("other.example", origins));
  EXPECT_TRUE(is_foreign_host_request("node.example.evil.example", origins));

  EXPECT_FALSE(is_foreign_host_request("anything.example", {"*"}));
}

TEST(http_host_check, loopback_literals)
{
  EXPECT_TRUE(is_loopback_literal("127.0.0.1"));
  EXPECT_TRUE(is_loopback_literal("::1"));
  EXPECT_FALSE(is_loopback_literal("0.0.0.0"));
  EXPECT_FALSE(is_loopback_literal("::"));
  EXPECT_FALSE(is_loopback_literal("192.168.0.1"));
  EXPECT_FALSE(is_loopback_literal("localhost"));
}
