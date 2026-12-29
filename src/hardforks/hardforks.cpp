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

#include "hardforks.h"
#include "veylorah_upgrade_heights.h"
#include "cryptonote_config.h"
#include "pq/pq_config.h"

// Release gate: a mainnet activation must not ship with beta/stressnet values.
static_assert(!veylorah_upgrade::mainnet_activation_set || CRYPTONOTE_BLOCK_GRANTED_FULL_REWARD_ZONE_V17 != 10000000,
  "Set a production CRYPTONOTE_BLOCK_GRANTED_FULL_REWARD_ZONE_V17 before enabling mainnet FCMP++ activation");
static_assert(!veylorah_upgrade::mainnet_activation_set || VEYLORAH_FULL_REWARD_ZONE_V17_OWNER_APPROVED == 1,
  "OWNER DECISION REQUIRED: confirm VEYLORAH_FULL_REWARD_ZONE_V17 (cryptonote_config.h) before enabling mainnet FCMP++ activation");

#undef VEYLORAH_DEFAULT_LOG_CATEGORY
#define VEYLORAH_DEFAULT_LOG_CATEGORY "blockchain.hardforks"

const hardfork_t mainnet_hard_forks[] = {
  // Live Veylorah schedule: v1..v16 activate at heights 1..16.
  { 1, 1, 0, 1341378001 },
  { 2, 2, 0, 1341378002 },
  { 3, 3, 0, 1341378003 },
  { 4, 4, 0, 1341378004 },
  { 5, 5, 0, 1341378005 },
  { 6, 6, 0, 1341378006 },
  { 7, 7, 0, 1341378007 },
  { 8, 8, 0, 1341378008 },
  { 9, 9, 0, 1341378009 },
  { 10, 10, 0, 1341378010 },
  { 11, 11, 0, 1341378011 },
  { 12, 12, 0, 1341378012 },
  { 13, 13, 0, 1341378013 },
  { 14, 14, 0, 1341378014 },
  { 15, 15, 0, 1341378015 },
  { 16, 16, 0, 1341378016 },

  // FCMP++/Carrot. Heights come from veylorah_upgrade_heights.h.
  // MAINNET VALUES ARE PLACEHOLDERS until the owner sets them.
  { 17, veylorah_upgrade::mainnet_v17_height, 0, veylorah_upgrade::mainnet_v17_time },
  { 18, veylorah_upgrade::mainnet_v18_height, 0, veylorah_upgrade::mainnet_v18_time },

  // Post-quantum payments (experimental). Height: pq::MAINNET_PQ_ACTIVATION_HEIGHT in
  // src/pq/pq_config.h, the one place it is set. See docs/mainnet-pq-activation.md.
  { pq::mainnet_pq_hard_fork.version, pq::mainnet_pq_hard_fork.height, pq::mainnet_pq_hard_fork.threshold, static_cast<time_t>(pq::mainnet_pq_hard_fork.time) },
};
const size_t num_mainnet_hard_forks = sizeof(mainnet_hard_forks) / sizeof(mainnet_hard_forks[0]);
// The mainnet table ends at the PQ fork version, which is the newest version there is.
static_assert(sizeof(mainnet_hard_forks) / sizeof(mainnet_hard_forks[0]) == 19,
  "the mainnet fork table has 18 entries up to FCMP++ and one for post-quantum payments");
static_assert(pq::HF_VERSION_PQ_PAYMENT == MAX_HF_VERSION,
  "the PQ fork version is the newest version mainnet can reach");
static_assert(pq::mainnet_pq_hard_fork.height > veylorah_upgrade::mainnet_v18_height
  && pq::mainnet_pq_hard_fork.time > veylorah_upgrade::mainnet_v18_time,
  "the mainnet PQ height must follow the mainnet v18 height");
static_assert(pq::testnet_pq_hard_fork.height > veylorah_upgrade::testnet_v18_height,
  "the testnet PQ height must follow the testnet v18 height in use");
const uint64_t mainnet_hard_fork_version_1_till = 1;

const hardfork_t testnet_hard_forks[] = {
  // Development-only activation schedule. First post-genesis blocks upgrade in sequence.
  { 1, 1, 0, 1341378001 },
  { 2, 2, 0, 1341378002 },
  { 3, 3, 0, 1341378003 },
  { 4, 4, 0, 1341378004 },
  { 5, 5, 0, 1341378005 },
  { 6, 6, 0, 1341378006 },
  { 7, 7, 0, 1341378007 },
  { 8, 8, 0, 1341378008 },
  { 9, 9, 0, 1341378009 },
  { 10, 10, 0, 1341378010 },
  { 11, 11, 0, 1341378011 },
  { 12, 12, 0, 1341378012 },
  { 13, 13, 0, 1341378013 },
  { 14, 14, 0, 1341378014 },
  { 15, 15, 0, 1341378015 },
  { 16, 16, 0, 1341378016 },

  // FCMP++/Carrot on private test networks.
  { 17, veylorah_upgrade::testnet_v17_height, 0, veylorah_upgrade::testnet_v17_time },
  { 18, veylorah_upgrade::testnet_v18_height, 0, veylorah_upgrade::testnet_v18_time },

  // Post-quantum payments (experimental, testnet only). The entry comes from
  // src/pq/pq_config.h, which has no mainnet or stagenet counterpart and refuses to
  // compile if one is added. Height: VEYLORAH_TESTNET_PQ_HEIGHT.
  { pq::testnet_pq_hard_fork.version, pq::testnet_pq_hard_fork.height, pq::testnet_pq_hard_fork.threshold, static_cast<time_t>(pq::testnet_pq_hard_fork.time) },
};
const size_t num_testnet_hard_forks = sizeof(testnet_hard_forks) / sizeof(testnet_hard_forks[0]);
const uint64_t testnet_hard_fork_version_1_till = 1;

const hardfork_t stagenet_hard_forks[] = {
  // version 1 from the start of the blockchain
  { 1, 1, 0, 1341378000 },

  // versions 2-7 in rapid succession from March 13th, 2018
  { 2, 32000, 0, 1521000000 },
  { 3, 33000, 0, 1521120000 },
  { 4, 34000, 0, 1521240000 },
  { 5, 35000, 0, 1521360000 },
  { 6, 36000, 0, 1521480000 },
  { 7, 37000, 0, 1521600000 },
  { 8, 176456, 0, 1537821770 },
  { 9, 177176, 0, 1537821771 },
  { 10, 269000, 0, 1550153694 },
  { 11, 269720, 0, 1550225678 },
  { 12, 454721, 0, 1571419280 },
  { 13, 675405, 0, 1598180817 },
  { 14, 676125, 0, 1598180818 },
  { 15, 1151000, 0, 1656629117 },
  { 16, 1151720, 0, 1656629118 },
};
const size_t num_stagenet_hard_forks = sizeof(stagenet_hard_forks) / sizeof(stagenet_hard_forks[0]);
