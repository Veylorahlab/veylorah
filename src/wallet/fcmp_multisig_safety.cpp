// Copyright (c) 2026, The Veylorah Project
//
// See fcmp_multisig_safety.h.

#include "fcmp_multisig_safety.h"

#include "common/util.h"
#include "common/private_append.h"

#include "memwipe.h"
#include "misc_log_ex.h"
#include "string_tools.h"

#include <boost/filesystem.hpp>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <set>
#include <unordered_set>
#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#else
#include <io.h>
#endif

#undef VEYLORAH_DEFAULT_LOG_CATEGORY
#define VEYLORAH_DEFAULT_LOG_CATEGORY "wallet.fcmp_multisig"

namespace tools
{
namespace wallet
{
namespace fcmp_safety
{
static constexpr const char JOURNAL_DOMAIN[] = "Veylorah FCMP++ multisig nonce use v1";
//----------------------------------------------------------------------------------------------------
static bool ensure_parent_directory(const std::string &path, std::string &error_out)
{
  const boost::filesystem::path parent = boost::filesystem::path(path).parent_path();
  if (parent.empty())
    return true;

  boost::system::error_code ec;
  if (!boost::filesystem::exists(parent, ec))
  {
    if (ec && ec != boost::system::errc::no_such_file_or_directory)
    {
      error_out = "cannot access nonce journal directory " + parent.string() + ": " + ec.message();
      return false;
    }
    ec.clear();
    boost::filesystem::create_directories(parent, ec);
  }
  if (ec || !boost::filesystem::is_directory(parent, ec))
  {
    error_out = "cannot create nonce journal directory " + parent.string() +
      (ec ? ": " + ec.message() : std::string(": not a directory"));
    return false;
  }
  return true;
}
#ifndef _WIN32
//----------------------------------------------------------------------------------------------------
// A newly created journal is only durable once its directory entry is.
static bool sync_parent_directory(const std::string &path, std::string &error_out)
{
  boost::filesystem::path parent = boost::filesystem::path(path).parent_path();
  if (parent.empty())
    parent = ".";
  int flags = O_RDONLY;
#ifdef O_CLOEXEC
  flags |= O_CLOEXEC;
#endif
#ifdef O_DIRECTORY
  flags |= O_DIRECTORY;
#endif
  const int fd = ::open(parent.string().c_str(), flags);
  if (fd < 0)
  {
    error_out = "cannot open nonce journal directory " + parent.string() + ": " + std::strerror(errno);
    return false;
  }
  const bool synced = ::fsync(fd) == 0;
  const int sync_error = errno;
  const bool closed = ::close(fd) == 0;
  if (!synced || !closed)
  {
    error_out = "cannot sync nonce journal directory " + parent.string() + ": " +
      std::strerror(synced ? errno : sync_error);
    return false;
  }
  return true;
}
#endif
//----------------------------------------------------------------------------------------------------
bool validate_unique_signing_batch(const fcmp_msig_tx_set &set, std::string &error_out)
{
  error_out.clear();
  std::unordered_set<crypto::hash> tx_hashes;
  std::unordered_set<crypto::key_image> key_images;
  std::unordered_set<crypto::public_key> onetime_addresses;
  for (const fcmp_msig_tx &tx : set.txs)
  {
    if (!tx_hashes.insert(tx.signable_tx_hash).second)
    {
      error_out = "duplicate signable transaction hash";
      return false;
    }
    for (const fcmp_msig_input &in : tx.inputs)
    {
      if (!key_images.insert(in.key_image).second)
      {
        error_out = "duplicate input key image";
        return false;
      }
      if (!onetime_addresses.insert(in.onetime_address).second)
      {
        error_out = "duplicate input one-time address";
        return false;
      }
    }
  }
  return true;
}
//----------------------------------------------------------------------------------------------------
crypto::hash journal_entry_id(const crypto::public_key &signer,
  const crypto::hash &signable_tx_hash,
  const crypto::public_key &onetime_address,
  const std::string &own_preprocess)
{
  std::string data(JOURNAL_DOMAIN);
  data.append(reinterpret_cast<const char*>(&signer), sizeof(signer));
  data.append(reinterpret_cast<const char*>(&signable_tx_hash), sizeof(signable_tx_hash));
  data.append(reinterpret_cast<const char*>(&onetime_address), sizeof(onetime_address));
  data.append(own_preprocess);
  return crypto::cn_fast_hash(data.data(), data.size());
}
//----------------------------------------------------------------------------------------------------
bool journal_contains(const std::vector<std::string> &paths, const crypto::hash &id, std::string &error_out)
{
  const std::string needle = epee::string_tools::pod_to_hex(id);
  for (const std::string &path : paths)
  {
    boost::system::error_code ec;
    const boost::filesystem::file_status st = boost::filesystem::status(path, ec);
    if (st.type() == boost::filesystem::file_not_found)
      continue;                                   // no journal yet: nothing recorded
    if (ec || st.type() != boost::filesystem::regular_file)
    {
      error_out = "cannot access nonce journal " + path + (ec ? ": " + ec.message() : std::string(": not a regular file"));
      return true;
    }
    std::ifstream in(path);
    if (!in)
    {
      error_out = "cannot read nonce journal " + path;
      return true;
    }
    std::string line;
    bool first = true;
    while (std::getline(in, line))
    {
      if (first)
      {
        first = false;
        if (line != JOURNAL_HEADER)
        {
          error_out = "unrecognised nonce journal " + path;
          return true;
        }
        continue;
      }
      if (line == needle)
        return true;
    }
    if (in.bad())
    {
      error_out = "error reading nonce journal " + path;
      return true;
    }
  }
  return false;
}
//----------------------------------------------------------------------------------------------------
static bool append_one(const std::string &path, const std::vector<crypto::hash> &ids, std::string &error_out)
{
  if (!ensure_parent_directory(path, error_out))
    return false;
  boost::system::error_code ec;
  const bool is_new = boost::filesystem::status(path, ec).type() == boost::filesystem::file_not_found;
  FILE *f = ::tools::open_private_append(path.c_str(), true);
  if (!f)
  {
    error_out = "cannot open nonce journal " + path + ": " + std::strerror(errno);
    return false;
  }
  std::string data;
  if (is_new)
    data += std::string(JOURNAL_HEADER) + "\n";
  for (const crypto::hash &id : ids)
    data += epee::string_tools::pod_to_hex(id) + "\n";
  bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size() && std::fflush(f) == 0;
#ifndef _WIN32
  ok = ok && ::fsync(::fileno(f)) == 0;
#else
  ok = ok && ::_commit(::_fileno(f)) == 0;
#endif
  ok = (std::fclose(f) == 0) && ok;
  if (!ok)
  {
    error_out = "cannot write nonce journal " + path;
    return false;
  }
#ifndef _WIN32
  if (is_new && !sync_parent_directory(path, error_out))
    return false;
#endif
  return true;
}
//----------------------------------------------------------------------------------------------------
bool journal_append(const std::vector<std::string> &paths, const std::vector<crypto::hash> &ids, std::string &error_out)
{
  if (paths.empty())
  {
    error_out = "no nonce journal configured";
    return false;
  }
  for (const std::string &path : paths)
    if (!append_one(path, ids, error_out))
      return false;
  return true;
}
//----------------------------------------------------------------------------------------------------
bool journal_check_and_append(const std::vector<std::string> &paths,
  const std::vector<crypto::hash> &ids,
  bool &already_used_out,
  std::string &error_out)
{
  already_used_out = false;
  error_out.clear();
  const std::unordered_set<crypto::hash> unique_ids(ids.begin(), ids.end());
  if (unique_ids.size() != ids.size())
  {
    error_out = "duplicate nonce journal id in signing batch";
    return false;
  }

  if (paths.empty())
  {
    error_out = "no nonce journal configured";
    return false;
  }

  // The last path is the per-account journal that every restored copy of a wallet shares, so two
  // processes can reach it at once. Hold a mutex for this process and a file lock for other
  // processes across the whole check and append, so that only one of them can record a nonce.
  // The lock is not waited for: a caller that cannot take it must not sign.
  static std::mutex journal_mutex;
  const std::lock_guard<std::mutex> lock(journal_mutex);
  const std::string lock_path = paths.back() + ".lock";
  if (!ensure_parent_directory(lock_path, error_out))
    return false;
  const ::tools::file_locker journal_file_lock(lock_path);
  if (!journal_file_lock.locked())
  {
    error_out = "cannot lock shared nonce journal " + paths.back();
    return false;
  }
  for (const crypto::hash &id : ids)
  {
    if (journal_contains(paths, id, error_out))
    {
      already_used_out = error_out.empty();
      return false;
    }
  }
  return journal_append(paths, ids, error_out);
}
//----------------------------------------------------------------------------------------------------
std::size_t purge_stale_nonces(fcmp_msig_state &state,
  const std::uint64_t current_height,
  const std::uint64_t max_age,
  const std::function<bool(const crypto::public_key &onetime_address)> &output_live)
{
  std::size_t removed = 0;
  for (auto it = state.nonces.begin(); it != state.nonces.end();)
  {
    const bool too_old = current_height > it->created_height && current_height - it->created_height > max_age;
    if (!it->usable_in_current_process || too_old || !output_live(it->onetime_address))
    {
      memwipe(&it->seed, sizeof(it->seed));
      it = state.nonces.erase(it);
      ++removed;
    }
    else
      ++it;
  }
  if (removed)
    MINFO("FCMP++ multisig: discarded " << removed << " unavailable or stale nonce record(s)");
  return removed;
}
//----------------------------------------------------------------------------------------------------
} //namespace fcmp_safety
} //namespace wallet
} //namespace tools
