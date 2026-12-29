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

// Post-quantum (experimental) payments: activation and network rules.
//
// These are COMPILE-TIME consensus constants, in the manner of
// veylorah_upgrade_heights.h. The feature exists on mainnet from
// MAINNET_PQ_ACTIVATION_HEIGHT, on the test network and on regtest. Stagenet has no
// FCMP++ fork and never gets this one. There is no command-line or config-file switch
// for any network, and the checks in pq_payment.cpp and pq_pool.cpp refuse stagenet
// whatever fork version or height they are handed. The static assertions at the end of
// this file stop the build if any of that is changed.

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

// Height at which the test network starts accepting PQ payments (fork version 19).
// The default follows the default test-network FCMP++ heights (2100 and 2120). Override
// it at build time with the CMake option -DVEYLORAH_TESTNET_PQ_HEIGHT=<height>; every node
// of a test network must be built with the same value.
#ifndef VEYLORAH_TESTNET_PQ_HEIGHT
#define VEYLORAH_TESTNET_PQ_HEIGHT 2200
#endif

// The experimental 44,544-byte profile is accepted on regtest. On the test network it is
// refused unless every node is built with -DVEYLORAH_TESTNET_PQ_A9=1.
#ifndef VEYLORAH_TESTNET_PQ_A9
#define VEYLORAH_TESTNET_PQ_A9 0
#endif

#if defined(VEYLORAH_MAINNET_PQ_HEIGHT) || defined(VEYLORAH_MAINNET_PQ_A9)
#error "The mainnet PQ activation is a fixed consensus constant (MAINNET_PQ_ACTIVATION_HEIGHT below); it has no build option"
#endif

namespace pq
{
  // Same values as cryptonote::network_type (cryptonote_config.h). This module is kept
  // free of node headers so it can be built and tested on its own; the node passes its
  // network type through network_from_node().
  enum class network : uint8_t
  {
    MAINNET = 0,
    TESTNET = 1,
    STAGENET = 2,
    FAKECHAIN = 3, // regtest and the test suites
    UNDEFINED = 255
  };

  constexpr network network_from_node(uint8_t cryptonote_network_type)
  {
    switch (cryptonote_network_type)
    {
      case 0: return network::MAINNET;
      case 1: return network::TESTNET;
      case 2: return network::STAGENET;
      case 3: return network::FAKECHAIN;
      default: return network::UNDEFINED;
    }
  }

  // Fork version that carries the feature. One above the FCMP++ versions 17 and 18.
  constexpr uint8_t HF_VERSION_PQ_PAYMENT = 19;

  // ==================================================================================
  // MAINNET ACTIVATION HEIGHT OF POST-QUANTUM PAYMENTS (fork version 19).
  // This is the one place to change it. Every mainnet node must run a build with the
  // same value; a node with another value forks off at the lower of the two heights.
  // Target: shortly after midnight UK time (UTC) on 1 Jan 2027, not before it. Block
  // 30,594 was mined at 13:24:56 UTC on 29 Dec 2026; at the 120-second target 32,410 is
  // about 02:00 UTC. The actual time depends on the hash rate. See
  // docs/mainnet-pq-activation.md.
  constexpr uint64_t MAINNET_PQ_ACTIVATION_HEIGHT = 32410;
  // ==================================================================================

  // Expected time of that block, for the fork-status messages only (it is not a
  // consensus rule). Derived from the height above, so it never needs editing.
  constexpr uint64_t MAINNET_PQ_ESTIMATE_ANCHOR_HEIGHT = 30594;
  constexpr int64_t MAINNET_PQ_ESTIMATE_ANCHOR_TIME = 1798550696; // block 30594, 2026-12-29 13:24:56 UTC
  constexpr int64_t MAINNET_PQ_ACTIVATION_TIME = MAINNET_PQ_ESTIMATE_ANCHOR_TIME
    + (static_cast<int64_t>(MAINNET_PQ_ACTIVATION_HEIGHT) - static_cast<int64_t>(MAINNET_PQ_ESTIMATE_ANCHOR_HEIGHT)) * 120;

  // Same shape as hardfork_t (hardforks/hardforks.h).
  struct fork_entry
  {
    uint8_t version;
    uint64_t height;
    uint8_t threshold;
    int64_t time;
  };

  // The entry the node appends to mainnet_hard_forks[].
  constexpr fork_entry mainnet_pq_hard_fork = {HF_VERSION_PQ_PAYMENT, MAINNET_PQ_ACTIVATION_HEIGHT, 0, MAINNET_PQ_ACTIVATION_TIME};
  // The entry the node appends to testnet_hard_forks[].
  constexpr fork_entry testnet_pq_hard_fork = {HF_VERSION_PQ_PAYMENT, VEYLORAH_TESTNET_PQ_HEIGHT, 0, 1798675200};
  // Regtest reaches the newest mainnet version at height 1; the PQ version follows at 2.
  constexpr fork_entry regtest_pq_hard_fork = {HF_VERSION_PQ_PAYMENT, 2, 0, 1798675201};

  // Networks on which a PQ payment may ever be valid (from the network's activation
  // height on; before it is_active() is false). Stagenet is not one of them.
  constexpr bool network_permitted(network n)
  {
    return n == network::MAINNET || n == network::TESTNET || n == network::FAKECHAIN;
  }

  // The fork entry for a network. Empty means the feature cannot activate there.
  constexpr std::optional<fork_entry> activation(network n)
  {
    switch (n)
    {
      case network::MAINNET: return mainnet_pq_hard_fork;
      case network::TESTNET: return testnet_pq_hard_fork;
      case network::FAKECHAIN: return regtest_pq_hard_fork;
      case network::STAGENET:
      case network::UNDEFINED:
        break;
    }
    return std::nullopt;
  }

  // True if PQ payments are consensus-valid on this network at this fork version.
  // The network test comes first and does not depend on the version.
  constexpr bool is_active(network n, uint8_t hf_version)
  {
    return network_permitted(n) && hf_version >= HF_VERSION_PQ_PAYMENT;
  }

  // --- transaction format -----------------------------------------------------------

  // A PQ payment transaction is: one version byte, one profile byte, one frame.
  // The version is one above CURRENT_TRANSACTION_VERSION (2), so every parser that does
  // not know PQ payments (every release before this one) refuses the blob.
  constexpr uint8_t PQ_TX_VERSION = 3;
  constexpr uint8_t PROFILE_A8 = 8; // 49,152-byte frame, default
  constexpr uint8_t PROFILE_A9 = 9; // 44,544-byte frame, experimental
  constexpr size_t FRAME_LEN_A8 = 49152;
  constexpr size_t FRAME_LEN_A9 = 44544;
  constexpr size_t TX_PREFIX_LEN = 2;

  // Exact frame length for a profile, 0 for an unknown one.
  constexpr size_t frame_len(uint8_t profile)
  {
    return profile == PROFILE_A8 ? FRAME_LEN_A8 : profile == PROFILE_A9 ? FRAME_LEN_A9 : 0;
  }

  // A withdrawal is a payment whose public fee is split: part goes to the block's miner,
  // the rest is paid out to one transparent output. The output is described by a
  // fixed-length descriptor that follows the frame in the transaction blob. The frame
  // itself is unchanged in length and layout; it names the descriptor through its 24-byte
  // transaction context (frame bytes 16 to 39), which the proof covers:
  //
  //   context[0]     = CONTEXT_WITHDRAWAL
  //   context[1..23] = first 23 bytes of SHA3-256("VEYPQWD1" | network tag | profile | descriptor)
  //
  // A frame with that first context byte is valid only with its descriptor, and a frame
  // without a descriptor must carry any other first byte, so a withdrawal cannot be
  // turned into a plain payment (whose whole fee would go to the miner) by cutting the
  // descriptor off.
  //
  // Descriptor, 163 bytes, integers little endian:
  //   0   8  amount paid out, atomic units, not zero, at most the frame's fee
  //   8  32  one-time address of the output
  //  40  32  amount commitment of the output
  //  72  32  blinding factor of the commitment (public: the amount is public anyway)
  // 104   8  encrypted amount
  // 112   3  view tag
  // 115  16  encrypted Janus anchor
  // 131  32  ephemeral public key
  constexpr size_t CONTEXT_AT = 16;
  constexpr size_t CONTEXT_LEN = 24;
  constexpr uint8_t CONTEXT_WITHDRAWAL = 0x57;
  constexpr size_t WITHDRAWAL_LEN = 163;
  constexpr size_t WITHDRAWAL_AMOUNT_AT = 0;
  constexpr size_t WITHDRAWAL_ADDRESS_AT = 8;
  constexpr size_t WITHDRAWAL_COMMITMENT_AT = 40;
  constexpr size_t WITHDRAWAL_BLINDING_AT = 72;
  constexpr size_t WITHDRAWAL_ENC_AMOUNT_AT = 104;
  constexpr size_t WITHDRAWAL_VIEW_TAG_AT = 112;
  constexpr size_t WITHDRAWAL_ANCHOR_AT = 115;
  constexpr size_t WITHDRAWAL_EPHEMERAL_AT = 131;
  // Offset of the first spent tag in a frame. It stands in for the first key image when
  // the output of a withdrawal is addressed: it is unique on the chain for the same reason.
  constexpr size_t FRAME_FIRST_TAG_AT = 72;

  // Length of the part of a PQ transaction after the version and profile bytes: the frame,
  // or the frame and a descriptor. 0 if neither.
  constexpr bool is_tx_body_len(uint8_t profile, size_t len)
  {
    const size_t f = frame_len(profile);
    return f != 0 && (len == f || len == f + WITHDRAWAL_LEN);
  }

  constexpr bool profile_enabled(network n, uint8_t profile)
  {
    if (!network_permitted(n))
      return false;
    if (profile == PROFILE_A8)
      return true;
    if (profile == PROFILE_A9)
      return n == network::FAKECHAIN || (n == network::TESTNET && VEYLORAH_TESTNET_PQ_A9 != 0);
    return false;
  }

  // Eight-byte network tag every frame must carry after its magic. It is covered by the
  // proof, so a frame made for one network is invalid on another. It also separates the
  // withdrawal context hash ("VEYPQWD1" | network tag | ...) between networks. Regtest
  // uses the tag of the lab's synthetic frames so that those can serve as test vectors.
  // Each network has its own tag; none may be reused (asserted below).
  constexpr const char *network_tag(network n)
  {
    switch (n)
    {
      case network::MAINNET: return "VEYMAIN1";
      case network::TESTNET: return "VEYTEST1";
      case network::FAKECHAIN: return "SYNTH001";
      default: return nullptr;
    }
  }

  // --- pool rules ------------------------------------------------------------------

  // A payment must be proven against the note-tree root at the end of one of this many
  // most recent blocks.
  constexpr size_t ANCHOR_WINDOW = 100;
  constexpr unsigned TREE_DEPTH = 32;
  constexpr uint64_t TREE_CAPACITY = uint64_t(1) << TREE_DEPTH;
  // Blocks that can be disconnected again. Older undo data is dropped.
  constexpr size_t MAX_UNDO_BLOCKS = 1000;

  // --- network rules, enforced by the compiler ------------------------------------

  namespace detail
  {
    constexpr bool same_tag(const char *a, const char *b)
    {
      for (size_t i = 0; i < 8; ++i)
        if (a[i] != b[i])
          return false;
      return true;
    }
    constexpr bool tag_is_8_chars(const char *a)
    {
      for (size_t i = 0; i < 8; ++i)
        if (a[i] == '\0')
          return false;
      return a[8] == '\0';
    }
  }

  // Stagenet: no FCMP++ fork, so no PQ fork either.
  static_assert(!network_permitted(network::STAGENET), "PQ payments must stay impossible on stagenet");
  static_assert(!network_permitted(network::UNDEFINED), "PQ payments need a known network");
  static_assert(!activation(network::STAGENET).has_value(), "there must be no stagenet fork entry for PQ payments");
  static_assert(!is_active(network::STAGENET, 255), "no fork version may activate PQ payments on stagenet");
  static_assert(network_tag(network::STAGENET) == nullptr && network_tag(network::UNDEFINED) == nullptr,
    "there must be no stagenet network tag");

  // Mainnet: one entry, fork version 19, at MAINNET_PQ_ACTIVATION_HEIGHT; A8 only.
  static_assert(network_permitted(network::MAINNET), "mainnet carries the PQ fork");
  static_assert(activation(network::MAINNET).has_value() && activation(network::MAINNET)->height == MAINNET_PQ_ACTIVATION_HEIGHT
    && activation(network::MAINNET)->version == HF_VERSION_PQ_PAYMENT && activation(network::MAINNET)->threshold == 0,
    "the mainnet PQ fork entry is MAINNET_PQ_ACTIVATION_HEIGHT at fork version 19");
  static_assert(!is_active(network::MAINNET, HF_VERSION_PQ_PAYMENT - 1) && is_active(network::MAINNET, HF_VERSION_PQ_PAYMENT),
    "on mainnet PQ payments are active from fork version 19 and not before");
  static_assert(profile_enabled(network::MAINNET, PROFILE_A8) && !profile_enabled(network::MAINNET, PROFILE_A9),
    "mainnet accepts the default A8 profile only; the experimental A9 profile stays off");
  // The mainnet v18 height is 24720 (veylorah_upgrade_heights.h; asserted against it in
  // hardforks.cpp). The PQ height must leave the FCMP++ transition behind it.
  static_assert(MAINNET_PQ_ACTIVATION_HEIGHT > 24720 && MAINNET_PQ_ACTIVATION_HEIGHT < 500000000ULL,
    "the mainnet PQ height must follow the mainnet v18 height and stay below CRYPTONOTE_MAX_BLOCK_NUMBER");
  static_assert(mainnet_pq_hard_fork.time > 1797681600 && mainnet_pq_hard_fork.time + 31557600 <= 2147483647,
    "the mainnet PQ time must follow the v18 time and, plus the status interval, fit a 32-bit time_t");

  // Tags: eight characters, one per network, never shared.
  static_assert(detail::tag_is_8_chars(network_tag(network::MAINNET)) && detail::tag_is_8_chars(network_tag(network::TESTNET))
    && detail::tag_is_8_chars(network_tag(network::FAKECHAIN)), "a network tag is eight characters");
  static_assert(!detail::same_tag(network_tag(network::MAINNET), network_tag(network::TESTNET))
    && !detail::same_tag(network_tag(network::MAINNET), network_tag(network::FAKECHAIN))
    && !detail::same_tag(network_tag(network::TESTNET), network_tag(network::FAKECHAIN)),
    "each network has its own PQ network tag; a tag must never be reused on another network");

  static_assert(network_from_node(0) == network::MAINNET && network_from_node(1) == network::TESTNET
    && network_from_node(2) == network::STAGENET && network_from_node(3) == network::FAKECHAIN,
    "network values must match cryptonote::network_type");

  static_assert(HF_VERSION_PQ_PAYMENT > 18, "the PQ fork version must follow the FCMP++ versions");
  // Versions 1 to 18 need a block each before this one. That it also follows the v18
  // height the node is built with is asserted where that height is known (hardforks.cpp).
  static_assert(testnet_pq_hard_fork.height > 18, "the testnet PQ height must follow the FCMP++ fork heights");
  static_assert(testnet_pq_hard_fork.height < 500000000ULL, "fork heights must stay below CRYPTONOTE_MAX_BLOCK_NUMBER");
  static_assert(testnet_pq_hard_fork.time + 31557600 <= 2147483647, "fork time plus the status interval must fit a 32-bit time_t");
  static_assert(PQ_TX_VERSION > 2, "the PQ transaction version must be unknown to existing parsers");
}
