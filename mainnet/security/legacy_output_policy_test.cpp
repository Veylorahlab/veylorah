#include "wallet/legacy_output_policy.h"
#include <iostream>
#include <stdexcept>
#include <cstdint>
#include <limits>
using tools::veylorah_legacy::histogram_satisfies_count;
int main() {
  unsigned cases = 0;
  const auto check = [&](bool result, bool expected, const char* message) {
    if (result != expected) throw std::runtime_error(message);
    ++cases;
  };
  // Regression: a recently swept legacy denomination has enough total outputs
  // for consensus mixing but too few old-enough decoys for a normal transfer.
  check(histogram_satisfies_count(17, 1, 16, true), false, "recent legacy candidates accepted");
  check(histogram_satisfies_count(17, 1, 16, false), true, "sweep eligibility changed");
  check(histogram_satisfies_count(16, 15, 16, true), false, "one missing decoy accepted");
  check(histogram_satisfies_count(16, 16, 16, true), true, "exact-size ring rejected");
  check(histogram_satisfies_count(15, 15, 16, true), false, "too few total outputs accepted");
  check(histogram_satisfies_count(15, 15, 16, false), false, "total-count threshold changed");
  check(histogram_satisfies_count(100, 80, 16, true), true, "established legacy pool rejected");
  check(histogram_satisfies_count(0, 0, 16, true), false, "empty pool accepted");
  check(histogram_satisfies_count(15, 100, 16, true), false, "invalid total-count response accepted");
  check(histogram_satisfies_count(std::numeric_limits<std::uint64_t>::max(), 16, 16, true), true, "large count overflowed");
  std::cout << "PASS " << cases << " legacy output age/count policy cases\n";
}
