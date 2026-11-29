#pragma once
#include <algorithm>
#include <utility>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>
#include "cryptonote_config.h"
#include "cryptonote_core/veylorah_reward_policy.h"

namespace tools { namespace veylorah_decoys {
static_assert(CRYPTONOTE_MINED_MONEY_UNLOCK_WINDOW >= CRYPTONOTE_DEFAULT_TX_SPENDABLE_AGE,
  "coinbase candidate allowance requires coinbase maturity at least ordinary maturity");
constexpr std::size_t output_rpc_chunk_size = 1000;

inline std::size_t locked_coinbase_allowance(std::uint64_t chain_height, bool funding_network) {
  // A conservative overlap window also covers the transition after funding ends.
  // chain_height is captured once for both request construction and response slicing.
  const std::uint64_t window_start = chain_height > CRYPTONOTE_MINED_MONEY_UNLOCK_WINDOW
    ? chain_height - CRYPTONOTE_MINED_MONEY_UNLOCK_WINDOW : 0;
  const bool funding_overlap = funding_network &&
    chain_height >= cryptonote::veylorah::funding_start &&
    window_start < cryptonote::veylorah::funding_end;
  const std::size_t outputs_per_coinbase = funding_overlap
    ? 1 + cryptonote::veylorah::weights.size() : 1;
  return outputs_per_coinbase * (CRYPTONOTE_MINED_MONEY_UNLOCK_WINDOW - CRYPTONOTE_DEFAULT_TX_SPENDABLE_AGE);
}
inline std::size_t request_count(std::size_t base, bool rct, std::uint64_t chain_height, bool funding_network) {
  const auto extra = rct ? locked_coinbase_allowance(chain_height, funding_network) : 0;
  if (base > std::numeric_limits<std::size_t>::max() - extra)
    throw std::overflow_error("decoy request count overflow");
  return base + extra;
}
// Enumerating the entire small pool already includes every usable known-ring
// member. Discard only this section's previously appended known-ring entries.
template<class T>
inline void reset_enumerated_section(std::vector<T>& request, std::vector<T>& secret_order, std::size_t start) {
  if (request.size() != secret_order.size() || start > request.size())
    throw std::logic_error("invalid decoy section boundary");
  request.resize(start);
  secret_order.resize(start);
}
// In the whole-pool path, asking for every candidate must not make the final
// ring use a predictable ascending prefix. Shuffle unique candidates before
// appending duplicate padding, so padding cannot bias the last index's weight.
template<class T, class Generator>
inline void shuffle_enumerated_section(std::vector<T>& secret_order, std::size_t start, Generator&& generator) {
  if (start > secret_order.size()) throw std::logic_error("invalid shuffle section boundary");
  std::shuffle(secret_order.begin() + start, secret_order.end(), std::forward<Generator>(generator));
}
inline std::size_t reserve_count(std::size_t inputs, std::size_t per_input) {
  if (per_input && inputs > std::numeric_limits<std::size_t>::max() / per_input)
    throw std::overflow_error("decoy reserve count overflow");
  return inputs * per_input;
}
}}
