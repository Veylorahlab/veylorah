// Veylorah FCMP++/Carrot upgrade activation heights.
//
// These are COMPILE-TIME consensus constants. There is deliberately no
// command-line or config-file override for mainnet: every mainnet node must
// agree on these values, and they are pinned by the upgrade release.
#pragma once
#include <cstdint>

namespace veylorah_upgrade {

// ===========================================================================
// MAINNET v17 / v18 -- NOT SET YET (set at testnet sign-off, ~7 Dec 2026)
//
// Owner target (revised 25 Nov 2026 17:20 UTC): docs/veylorah/DECISION-MAINNET-V17-V18-HEIGHTS.md
//   v17 ~ 18300, about Thu 10 Dec 2026 14:00 UTC; v18 = v17 + 720 (~ 19020, about Fri 11 Dec 2026).
//   The heights are re-estimated from the live tip at testnet sign-off before they are set here.
//
// The owner sets the four OWNER values below and then mainnet_activation_set = true, in the same
// commit as the signed upgrade manifest. While mainnet_activation_set is false, the hard-fork table
// uses the unreachable placeholder heights, so a mainnet build of this tree keeps the live v16 rules
// at every reachable height: it never activates v17/v18 on mainnet.
// Mainnet activation is also refused at compile time unless VEYLORAH_FULL_REWARD_ZONE_V17 is
// owner-approved (hardforks.cpp; approved 25 Nov 2026: 300000). There is no command-line or config-file override.
// ===========================================================================
constexpr bool     mainnet_activation_set = false;
constexpr uint64_t MAINNET_V17_HEIGHT     = 0;  // OWNER: set at sign-off (target ~18300)
constexpr uint64_t MAINNET_V18_HEIGHT     = 0;  // OWNER: set at sign-off (v17 + 720)
constexpr int64_t  MAINNET_V17_TIME       = 0;  // OWNER: expected UTC unix time of MAINNET_V17_HEIGHT (target ~1796911200 = Thu 10 Dec 2026 14:00 UTC)
constexpr int64_t  MAINNET_V18_TIME       = 0;  // OWNER: expected UTC unix time of MAINNET_V18_HEIGHT (target ~1796997600 = Fri 11 Dec 2026 14:00 UTC)

// Derived values. Do not edit.
constexpr uint64_t mainnet_placeholder_v17_height = 400000000; // ~1,500 years at 2-minute blocks
constexpr uint64_t mainnet_placeholder_v18_height = 400000720;
constexpr uint64_t mainnet_v17_height = mainnet_activation_set ? MAINNET_V17_HEIGHT : mainnet_placeholder_v17_height;
constexpr uint64_t mainnet_v18_height = mainnet_activation_set ? MAINNET_V18_HEIGHT : mainnet_placeholder_v18_height;
constexpr int64_t  mainnet_v17_time   = mainnet_activation_set ? MAINNET_V17_TIME : 2114380800; // 2037-01-01 placeholder (see the 32-bit check below)
constexpr int64_t  mainnet_v18_time   = mainnet_activation_set ? MAINNET_V18_TIME : 2114380801;

// HardFork::get_state adds up to DEFAULT_FORKED_TIME (31557600 s, src/cryptonote_basic/hardfork.h)
// to the last scheduled fork time. On 32-bit targets time_t is int32, so every scheduled time plus
// that interval must stay within INT32_MAX (checked here with 64-bit arithmetic).
constexpr int64_t veylorah_max_fork_status_interval = 31557600;
constexpr int64_t veylorah_int32_max = 2147483647;
static_assert(mainnet_v17_time + veylorah_max_fork_status_interval <= veylorah_int32_max
  && mainnet_v18_time + veylorah_max_fork_status_interval <= veylorah_int32_max,
  "mainnet v17/v18 times plus the hard-fork status interval must fit a 32-bit time_t");

static_assert(mainnet_activation_set || (MAINNET_V17_HEIGHT == 0 && MAINNET_V18_HEIGHT == 0),
  "set mainnet_activation_set = true together with the mainnet v17/v18 heights");
static_assert(!mainnet_activation_set || (MAINNET_V17_HEIGHT > 10000 + 720 && MAINNET_V18_HEIGHT > MAINNET_V17_HEIGHT
  && MAINNET_V18_HEIGHT - MAINNET_V17_HEIGHT <= 10080),
  "mainnet v17 must follow the miner-privacy height 10000, and v18 must follow v17 within 2 weeks");
static_assert(!mainnet_activation_set || (MAINNET_V17_TIME > 1764000000 && MAINNET_V18_TIME > MAINNET_V17_TIME),
  "set the expected activation times together with the heights");

// ---------------------------------------------------------------------------
// TESTNET -- private, disposable test networks.
// The miner-privacy upgrade (cryptonote_core/veylorah_miner_privacy.h) is
// testnet height 2000 by default, and it must activate before v17, so the
// release testnet forks at 2100 / 2120.
// A QA build may lower these at COMPILE time only, together with the
// miner-privacy QA override, e.g.
//   -DVEYLORAH_TESTNET_MINER_PRIVACY_HEIGHT=100
//   -DVEYLORAH_TESTNET_V17_HEIGHT=300 -DVEYLORAH_TESTNET_V18_HEIGHT=320
// release_check refuses production approval for any such override.
// Mainnet values above have no override of any kind.
// ---------------------------------------------------------------------------
#ifndef VEYLORAH_TESTNET_V17_HEIGHT
#define VEYLORAH_TESTNET_V17_HEIGHT 2100
#endif
#ifndef VEYLORAH_TESTNET_V18_HEIGHT
#define VEYLORAH_TESTNET_V18_HEIGHT 2120
#endif
constexpr uint64_t testnet_v17_default_height = 2100;
constexpr uint64_t testnet_v18_default_height = 2120;
constexpr uint64_t testnet_v17_height = VEYLORAH_TESTNET_V17_HEIGHT;
constexpr uint64_t testnet_v18_height = VEYLORAH_TESTNET_V18_HEIGHT;
constexpr bool testnet_fork_heights_overridden =
  testnet_v17_height != testnet_v17_default_height || testnet_v18_height != testnet_v18_default_height;
constexpr int64_t  testnet_v17_time   = 1763856000; // 2025-11-23
constexpr int64_t  testnet_v18_time   = 1763856001;
static_assert(testnet_v17_time + veylorah_max_fork_status_interval <= veylorah_int32_max
  && testnet_v18_time + veylorah_max_fork_status_interval <= veylorah_int32_max,
  "testnet v17/v18 times plus the hard-fork status interval must fit a 32-bit time_t");

// ---------------------------------------------------------------------------
// Timestamp-lock anchors (consensus).
// An output locked until a unix TIME is placed in the FCMP++ tree at the block
// height that time corresponds to. The conversion counts DIFFICULTY_TARGET_V2
// seconds per block from one fixed, already-mined block of each network. The
// result is stored in every node's database and in wallets, so these pairs must
// never change once a release carries them. They are facts read from the chain,
// not forecasts:
//   mainnet block 10000 (miner-privacy activation)
//     hash 607b445d2ac9eec507fb93e6fdac49e1370efd9dbce9ad49b7f677f8eedb196f
//     timestamp 1795867122 = 2026-11-28 11:58:42 UTC
//   public FCMP++ testnet block 120 (v17 activation)
//     hash 780f908805e683838d60fd82d5cde4e4aa9d639055c8c4da4b82dc01ebcbff7e
//     timestamp 1795968413
// ---------------------------------------------------------------------------
constexpr uint64_t mainnet_timestamp_lock_anchor_height = 10000;
constexpr uint64_t mainnet_timestamp_lock_anchor_time   = 1795867122;
constexpr uint64_t testnet_timestamp_lock_anchor_height = 120;
constexpr uint64_t testnet_timestamp_lock_anchor_time   = 1795968413;

static_assert(mainnet_v17_height > 16 && mainnet_v18_height > mainnet_v17_height, "mainnet fork order");
static_assert(testnet_v17_height > 16 && testnet_v18_height > testnet_v17_height, "testnet fork order");
static_assert(mainnet_v18_height < 500000000ULL, "fork heights must stay below CRYPTONOTE_MAX_BLOCK_NUMBER");

}
