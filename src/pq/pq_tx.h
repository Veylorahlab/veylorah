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

// Post-quantum (experimental) payments: how the node carries them.
//
// Two things live here, both free of node headers:
//
//   * the parse gate. A PQ payment is a transaction blob that starts with version byte 3.
//     The transaction parser refuses that version unless the gate is open, and the gate
//     can only be opened for a network that has a PQ fork entry: mainnet, the test
//     network and regtest. It is a property of the process, not of a height: the parser
//     does not know the height of what it reads (blocks are parsed ahead of the chain tip
//     while syncing). Before the network's activation height a parsed PQ payment is
//     refused by the fork-version rules on every path (transaction pool: NOT_ACTIVE;
//     block: no PQ block is open, so the block is invalid). A stagenet process never
//     opens the gate, so there the parser behaves exactly as it did before this module
//     existed.
//
//   * the deposit marker. A deposit moves a public amount of VEY into the PQ pool. It is
//     an ordinary transaction whose fee field carries the deposited amount on top of the
//     real fee, and whose extra field holds the marker below. On a network and fork
//     version where PQ payments are active the amount is withheld from the block reward
//     (it leaves the transparent supply) and credited to the pool as one note. Before
//     activation, and on stagenet, the marker has no consensus meaning at all.

#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "pq_config.h"

namespace pq
{
  // --- parse gate --------------------------------------------------------------------

  namespace detail
  {
    inline std::atomic<bool> &tx_parse_gate()
    {
      static std::atomic<bool> gate{false};
      return gate;
    }
  }

  // True once a process has declared that it runs on a network that permits PQ payments.
  inline bool tx_parsing_enabled()
  {
    return detail::tx_parse_gate().load(std::memory_order_relaxed);
  }

  // Opens the gate if, and only if, the network permits PQ payments. Returns whether the
  // gate is open afterwards for this network. There is no way to open it for stagenet:
  // the test is network_permitted(), which the static assertions of pq_config.h pin to
  // mainnet, the test network and regtest.
  inline bool enable_tx_parsing(network n)
  {
    if (!network_permitted(n))
      return false;
    detail::tx_parse_gate().store(true, std::memory_order_relaxed);
    return true;
  }

  // For test programs that exercise several networks in one process.
  inline void testing_close_tx_parsing()
  {
    detail::tx_parse_gate().store(false, std::memory_order_relaxed);
  }

  // --- deposit marker ------------------------------------------------------------------

  // The marker is a well-formed extra-nonce field, so every existing extra parser steps
  // over it:  0x02 | 0x31 | 0xD0 | "VEYPQDEP" | opening (32) | amount (8, little endian).
  // A transaction carries a deposit if it is a version 2, non-coinbase transaction and
  // these 51 bytes occur anywhere in its extra field; the first occurrence counts. The
  // rule is a plain byte search on purpose: it does not depend on how the rest of the
  // extra field parses, or on the order a wallet sorts its fields in. The extra field is
  // signed with the rest of the transaction, so only its author can put a marker there,
  // and a marker costs its author the amount it names.
  constexpr size_t DEPOSIT_MARKER_LEN = 51;
  constexpr uint8_t DEPOSIT_MARKER_HEAD[11] = {0x02, 0x31, 0xD0, 'V', 'E', 'Y', 'P', 'Q', 'D', 'E', 'P'};

  struct deposit
  {
    std::array<uint8_t, 32> opening; // the note's opening digest, chosen by the depositor
    uint64_t amount;                 // atomic units, public
  };

  inline bool find_deposit(const uint8_t *extra, size_t len, deposit &out)
  {
    if (extra == nullptr || len < DEPOSIT_MARKER_LEN)
      return false;
    for (size_t at = 0; at + DEPOSIT_MARKER_LEN <= len; ++at)
    {
      const uint8_t *m = extra + at;
      if (std::memcmp(m, DEPOSIT_MARKER_HEAD, sizeof(DEPOSIT_MARKER_HEAD)) != 0)
        continue;
      std::memcpy(out.opening.data(), m + 11, 32);
      uint64_t amount = 0;
      for (size_t i = 0; i < 8; ++i)
        amount |= uint64_t(m[43 + i]) << (8 * i);
      out.amount = amount;
      return true;
    }
    return false;
  }

  inline bool find_deposit(const std::vector<uint8_t> &extra, deposit &out)
  {
    return find_deposit(extra.data(), extra.size(), out);
  }

  inline void append_deposit(std::vector<uint8_t> &extra, const deposit &d)
  {
    extra.insert(extra.end(), DEPOSIT_MARKER_HEAD, DEPOSIT_MARKER_HEAD + sizeof(DEPOSIT_MARKER_HEAD));
    extra.insert(extra.end(), d.opening.begin(), d.opening.end());
    for (size_t i = 0; i < 8; ++i)
      extra.push_back(uint8_t(d.amount >> (8 * i)));
  }

  static_assert(sizeof(DEPOSIT_MARKER_HEAD) + 32 + 8 == DEPOSIT_MARKER_LEN, "deposit marker layout");
  static_assert(DEPOSIT_MARKER_HEAD[1] == DEPOSIT_MARKER_LEN - 2, "the marker must be one complete extra-nonce field");
}
