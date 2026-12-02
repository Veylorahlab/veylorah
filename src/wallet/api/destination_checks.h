// Copyright (c) 2026, The Veylorah Project
//
// Checks on the destination list handed to the wallet API before a transaction is built.

#pragma once

#include <cstddef>

namespace Veylorah
{
  enum class destination_list_error
  {
    none,
    no_destination,          //!< nothing to send to
    sweep_needs_one,         //!< "send all" given more than one destination
    amounts_mismatch         //!< a different number of amounts than destinations
  };

  /*!
   * \param n_destinations  number of destination addresses given
   * \param has_amounts     false means "send everything", which goes to a single address
   * \param n_amounts       number of amounts given; ignored unless `has_amounts`
   *
   * A transaction always needs somewhere to go. Without this check an empty list reached
   * transaction construction with a destination that had never been filled in.
   */
  inline destination_list_error check_destination_list(const std::size_t n_destinations, const bool has_amounts, const std::size_t n_amounts) noexcept
  {
    if (n_destinations == 0)
      return destination_list_error::no_destination;
    if (!has_amounts && n_destinations != 1)
      return destination_list_error::sweep_needs_one;
    if (has_amounts && n_amounts != n_destinations)
      return destination_list_error::amounts_mismatch;
    return destination_list_error::none;
  }
}
