// Copyright (c) 2026, The Veylorah Project

#include "gtest/gtest.h"

#include "wallet/api/destination_checks.h"

using Veylorah::check_destination_list;
using Veylorah::destination_list_error;

TEST(wallet_api_destination_checks, empty_list_is_refused)
{
  // "send all" with nowhere to send it
  EXPECT_EQ(destination_list_error::no_destination, check_destination_list(0, false, 0));
  // amounts given, but still no destination; an empty amount list matches an empty
  // destination list, so only the destination check can catch it
  EXPECT_EQ(destination_list_error::no_destination, check_destination_list(0, true, 0));
  EXPECT_EQ(destination_list_error::no_destination, check_destination_list(0, true, 2));
}

TEST(wallet_api_destination_checks, send_all_takes_exactly_one_destination)
{
  EXPECT_EQ(destination_list_error::none, check_destination_list(1, false, 0));
  EXPECT_EQ(destination_list_error::sweep_needs_one, check_destination_list(2, false, 0));
  EXPECT_EQ(destination_list_error::sweep_needs_one, check_destination_list(16, false, 0));
}

TEST(wallet_api_destination_checks, amounts_must_match_destinations)
{
  EXPECT_EQ(destination_list_error::none, check_destination_list(1, true, 1));
  EXPECT_EQ(destination_list_error::none, check_destination_list(3, true, 3));
  EXPECT_EQ(destination_list_error::amounts_mismatch, check_destination_list(3, true, 2));
  EXPECT_EQ(destination_list_error::amounts_mismatch, check_destination_list(1, true, 0));
}
