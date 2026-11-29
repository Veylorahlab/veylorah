// Veylorah devnet funding policy. No additional issuance or premine.
#pragma once
#include <array>
#include <cstdint>

namespace cryptonote { namespace veylorah {
constexpr uint64_t funding_start = 16; // First v16 block on this private devnet.
constexpr uint64_t funding_blocks = 6ULL * 365 * 24 * 60 / 2;
constexpr uint64_t funding_end = funding_start + funding_blocks; // exclusive
// Shares of the 20% pool, using Zcash's September 2016 proportions.
constexpr std::array<uint64_t, 4> weights{{572, 165, 119, 144}};
struct reward_split {
  uint64_t miner;
  std::array<uint64_t, 4> funds;
};
inline bool active(uint64_t height) {
  return height >= funding_start && height < funding_end;
}
inline reward_split split(uint64_t subsidy, uint64_t height) {
  reward_split result{subsidy, {{0, 0, 0, 0}}};
  if (!active(height)) return result;
  const uint64_t pool = subsidy / 5;
  result.miner -= pool;
  uint64_t assigned = 0;
  for (unsigned i = 0; i < 3; ++i) {
    // Quotient/remainder form avoids overflow, even at UINT64_MAX.
    result.funds[i] = (pool / 1000) * weights[i]
      + ((pool % 1000) * weights[i]) / 1000;
    assigned += result.funds[i];
  }
  result.funds[3] = pool - assigned; // Integer rounding goes to community fund.
  return result;
}
}}
