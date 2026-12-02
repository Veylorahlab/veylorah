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

#include "gtest/gtest.h"

#include "rpc/block_submission_scoring.h"

TEST(rpc_block_submission_scoring, failed_verification_is_an_offense)
{
  cryptonote::block_verification_context bvc{};
  bvc.m_verifivation_failed = true;
  EXPECT_TRUE(cryptonote::is_block_submission_offense(bvc));
}

TEST(rpc_block_submission_scoring, bad_proof_of_work_is_an_offense)
{
  cryptonote::block_verification_context bvc{};
  bvc.m_bad_pow = true;
  EXPECT_TRUE(cryptonote::is_block_submission_offense(bvc));
}

TEST(rpc_block_submission_scoring, losing_a_race_is_not_an_offense)
{
  // accepted, but as an alternative block rather than on the main chain
  cryptonote::block_verification_context alternative{};
  EXPECT_FALSE(cryptonote::is_block_submission_offense(alternative));

  // parent not known to this node yet
  cryptonote::block_verification_context orphaned{};
  orphaned.m_marked_as_orphaned = true;
  EXPECT_FALSE(cryptonote::is_block_submission_offense(orphaned));

  // the same block was already submitted
  cryptonote::block_verification_context duplicate{};
  duplicate.m_already_exists = true;
  EXPECT_FALSE(cryptonote::is_block_submission_offense(duplicate));
}
