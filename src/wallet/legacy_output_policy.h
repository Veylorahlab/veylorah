#pragma once
#include <cstdint>

namespace tools { namespace veylorah_legacy {
// The daemon histogram's "unlocked" count excludes recent outputs by ordinary
// spendable age only. Final output RPC checks still enforce actual unlock_time.
// Consensus unmixable/sweep eligibility must retain total-count semantics.
inline bool histogram_satisfies_count(std::uint64_t total, std::uint64_t age_eligible,
    std::uint64_t required, bool require_age_eligible_count) {
  return total >= required && (!require_age_eligible_count || age_eligible >= required);
}
}}
