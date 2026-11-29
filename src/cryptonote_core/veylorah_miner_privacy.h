// Veylorah miner-privacy upgrade (consensus).
//
// From the activation height below, the miner output (coinbase output 0) of a
// funded block is derived from a fresh random key published as additional tx
// public key 0, instead of the public deterministic funding key. Funding
// outputs 1-4 keep the deterministic key and are validated exactly as before.
//
// The heights are consensus constants. They are compiled in and there is no
// runtime option to change them. The mainnet value has no build-time override.
#pragma once
#include <cstdint>
#include "cryptonote_config.h"
#include "veylorah_reward_policy.h"

namespace cryptonote { namespace veylorah {
// OWNER DECISION before release: first mainnet block that must use the new
// coinbase layout. It must be above the chain tip at release time plus the
// upgrade lead time.
constexpr uint64_t miner_privacy_mainnet_height = 10000;

// Testnet only. A QA build may override it at compile time, for example
// -DVEYLORAH_TESTNET_MINER_PRIVACY_HEIGHT=100 in CMAKE_CXX_FLAGS.
// release_check prints the compiled value and flags any override.
constexpr uint64_t miner_privacy_testnet_default_height = 2000;
#ifndef VEYLORAH_TESTNET_MINER_PRIVACY_HEIGHT
#define VEYLORAH_TESTNET_MINER_PRIVACY_HEIGHT 2000
#endif
constexpr uint64_t miner_privacy_testnet_height = VEYLORAH_TESTNET_MINER_PRIVACY_HEIGHT;
constexpr bool miner_privacy_testnet_height_overridden =
  miner_privacy_testnet_height != miner_privacy_testnet_default_height;

// Both heights must fall strictly inside the funded range [funding_start, funding_end):
// at or after funding_end there are no funded coinbases and the upgrade would
// silently do nothing.
static_assert(miner_privacy_mainnet_height > funding_start, "miner privacy must activate after funding starts");
static_assert(miner_privacy_testnet_height > funding_start, "miner privacy must activate after funding starts");
static_assert(miner_privacy_mainnet_height < funding_end, "miner privacy must activate before funding ends");
static_assert(miner_privacy_testnet_height < funding_end, "miner privacy must activate before funding ends");

// Number of additional tx public keys in a post-activation funded coinbase:
// one per output (miner + 4 funds), as wallets require.
constexpr size_t miner_privacy_additional_keys = 5;

inline bool miner_privacy_active(uint64_t height, network_type nettype) {
  if (nettype == MAINNET) return height >= miner_privacy_mainnet_height;
  if (nettype == TESTNET) return height >= miner_privacy_testnet_height;
  return false;
}
}}
