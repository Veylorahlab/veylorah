// Copyright (c) 2026, The Veylorah Project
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

#pragma once

#include <cstdint>
#include <vector>

namespace tools
{
namespace fee_bounds
{
  //! Headroom applied on top of the largest fee the protocol can produce.
  constexpr std::uint64_t FEE_ESTIMATE_MARGIN = 2;

  /*!
   * \brief Largest per-byte fee a daemon can legitimately return for each fee level.
   *
   * The daemon derives its fee levels from the block reward and the median block
   * weights. The reward only falls as coins are emitted and the medians are floored
   * at the penalty-free zone, so evaluating the daemon's own formulas at the largest
   * reward and the smallest medians gives a value no honest daemon can exceed. Both
   * scaling formulas (2021 and 2026) are evaluated and the larger result is kept per
   * level, so the bound does not depend on which fork the wallet believes is active.
   * FEE_ESTIMATE_MARGIN is applied on top.
   *
   * \return One ceiling per fee level, lowest level first.
   */
  const std::vector<std::uint64_t>& max_fee_estimates();

  //! \return The only fee quantization mask the daemon code can produce (upper bound).
  std::uint64_t max_fee_quantization_mask();

  //! \return True iff `fees` is non-empty and every level is within `max_fee_estimates()`.
  bool fees_within_bounds(const std::vector<std::uint64_t> &fees);

  //! \return True iff `mask` is non-zero and no larger than `max_fee_quantization_mask()`.
  bool quantization_mask_within_bounds(std::uint64_t mask);
}
}
