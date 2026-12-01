// Copyright (c) 2026, The Veylorah Project
//
// See multisig_fcmp.h.

#include "multisig_fcmp.h"

#include "carrot_impl/tx_builder_inputs.h"
#include "cryptonote_basic/account.h"
#include "fcmp_pp/fcmp_pp_rust/fcmp_pp_msig.h"
#include "misc_log_ex.h"
#include "ringct/rctOps.h"
#include "scope_guard.h"

#include <algorithm>
#include <map>
#include <set>

#undef VEYLORAH_DEFAULT_LOG_CATEGORY
#define VEYLORAH_DEFAULT_LOG_CATEGORY "multisig.fcmp"

namespace multisig
{
namespace fcmp
{
static constexpr const char SHARE_PROOF_DOMAIN[] = "Veylorah multisig share key proof v1";
static constexpr const char SYNC_INFO_DOMAIN[] = "Veylorah multisig sync info v2";
static_assert(sizeof(FcmpRerandomizedOutputCompressed) == 256, "unexpected rerandomized output size");
//----------------------------------------------------------------------------------------------------------------------
std::string error_string(const int code)
{
  switch (code)
  {
    case FCMP_PP_MSIG_E_OK: return "ok";
    case FCMP_PP_MSIG_E_NULL: return "null argument";
    case FCMP_PP_MSIG_E_PARAMS: return "invalid parameters";
    case FCMP_PP_MSIG_E_ENCODING: return "invalid encoding";
    case FCMP_PP_MSIG_E_SHARE_SET: return "inconsistent multisig share set";
    case FCMP_PP_MSIG_E_GROUP_KEY: return "share keys do not sum to the multisig public spend key";
    case FCMP_PP_MSIG_E_OWN_SHARES: return "local multisig keys do not match the announced share set";
    case FCMP_PP_MSIG_E_KEYS: return "invalid threshold keys";
    case FCMP_PP_MSIG_E_BUFFER: return "buffer size";
    case FCMP_PP_MSIG_E_OPENING: return "output opening does not match the multisig key (wrong key image / offset)";
    case FCMP_PP_MSIG_E_PREPROCESS_MISMATCH: return "nonce does not belong to this signing session (refusing to reuse it)";
    case FCMP_PP_MSIG_E_FROST: return "FROST signing error";
    case FCMP_PP_MSIG_E_INVALID_SHARE: return "invalid signature share";
    case FCMP_PP_MSIG_E_SIGNING_SET: return "invalid signing set";
    default: return "unknown error " + std::to_string(code);
  }
}
//----------------------------------------------------------------------------------------------------------------------
crypto::hash share_proof_message(const crypto::public_key &group_spend_pubkey,
  const crypto::public_key &signer,
  const crypto::public_key &share_pubkey)
{
  std::string data(SHARE_PROOF_DOMAIN);
  data.append(reinterpret_cast<const char*>(&group_spend_pubkey), sizeof(crypto::public_key));
  data.append(reinterpret_cast<const char*>(&signer), sizeof(crypto::public_key));
  data.append(reinterpret_cast<const char*>(&share_pubkey), sizeof(crypto::public_key));
  return crypto::cn_fast_hash(data.data(), data.size());
}
//----------------------------------------------------------------------------------------------------------------------
crypto::hash sync_info_message(const std::string &transcript)
{
  std::string data(SYNC_INFO_DOMAIN);
  data.append(transcript);
  return crypto::cn_fast_hash(data.data(), data.size());
}
//----------------------------------------------------------------------------------------------------------------------
share_announcement make_share_announcement(const cryptonote::account_keys &keys,
  const crypto::public_key &signer)
{
  share_announcement ann;
  ann.signer = signer;
  for (const crypto::secret_key &k : keys.m_multisig_keys)
  {
    crypto::public_key pk;
    CHECK_AND_ASSERT_THROW_MES(crypto::secret_key_to_public_key(k, pk), "failed to derive multisig share pubkey");
    crypto::signature sig;
    crypto::generate_signature(share_proof_message(keys.m_account_address.m_spend_public_key, signer, pk), pk, k, sig);
    ann.share_pubkeys.push_back(pk);
    ann.proofs.push_back(sig);
  }
  return ann;
}
//----------------------------------------------------------------------------------------------------------------------
bool verify_share_announcement(const share_announcement &ann,
  const crypto::public_key &group_spend_pubkey,
  std::string &error_out)
{
  if (ann.share_pubkeys.empty() || ann.share_pubkeys.size() != ann.proofs.size())
  {
    error_out = "malformed share announcement";
    return false;
  }
  std::set<crypto::public_key> seen;
  for (std::size_t i = 0; i < ann.share_pubkeys.size(); ++i)
  {
    const crypto::public_key &pk = ann.share_pubkeys[i];
    if (!rct::isInMainSubgroup(rct::pk2rct(pk)) || rct::pk2rct(pk) == rct::identity())
    {
      error_out = "share key not in the main subgroup";
      return false;
    }
    if (!seen.insert(pk).second)
    {
      error_out = "duplicate share key in announcement";
      return false;
    }
    if (!crypto::check_signature(share_proof_message(group_spend_pubkey, ann.signer, pk), pk, ann.proofs[i]))
    {
      error_out = "invalid share key proof of knowledge";
      return false;
    }
  }
  return true;
}
//----------------------------------------------------------------------------------------------------------------------
bool derive_threshold_keys(const cryptonote::account_keys &keys,
  const std::uint32_t threshold,
  const std::vector<crypto::public_key> &sorted_signers,
  const crypto::public_key &local_signer,
  const std::vector<share_announcement> &announcements,
  epee::wipeable_string &keys_out,
  std::string &error_out)
{
  const std::size_t n = sorted_signers.size();
  if (n < 2 || n > FCMP_PP_MSIG_MAX_SIGNERS || threshold < 2 || threshold > n)
  {
    error_out = "unsupported multisig parameters";
    return false;
  }
  if (!std::is_sorted(sorted_signers.begin(), sorted_signers.end()))
  {
    error_out = "signer list not sorted";
    return false;
  }
  const crypto::public_key &group_key = keys.m_account_address.m_spend_public_key;

  std::map<crypto::public_key, std::uint32_t> masks; // S_E -> holders
  std::uint16_t my_index = 0;
  for (std::size_t j = 0; j < n; ++j)
  {
    const crypto::public_key &signer = sorted_signers[j];
    if (signer == local_signer)
      my_index = static_cast<std::uint16_t>(j + 1);
    const auto it = std::find_if(announcements.begin(), announcements.end(),
      [&](const share_announcement &a){ return a.signer == signer; });
    if (it == announcements.end())
    {
      error_out = "missing share announcement from a signer (import multisig info from all signers)";
      return false;
    }
    if (!verify_share_announcement(*it, group_key, error_out))
      return false;
    for (const crypto::public_key &pk : it->share_pubkeys)
      masks[pk] |= (1u << j);
  }
  if (my_index == 0)
  {
    error_out = "local signer is not in the signer list";
    return false;
  }

  std::string held;
  const epee::scope_guard held_wiper([&]{ if (!held.empty()) memwipe(&held[0], held.size()); });
  for (const crypto::secret_key &k : keys.m_multisig_keys)
    held.append(reinterpret_cast<const char*>(&k), sizeof(k));
  std::string pks;
  std::vector<std::uint32_t> mask_v;
  for (const auto &e : masks)
  {
    pks.append(reinterpret_cast<const char*>(&e.first), sizeof(crypto::public_key));
    mask_v.push_back(e.second);
  }

  std::string out(fcmp_pp_msig_keys_size(static_cast<std::uint16_t>(n)), '\0');
  const epee::scope_guard out_wiper([&]{ memwipe(&out[0], out.size()); });
  uintptr_t out_len = 0;
  const int r = fcmp_pp_msig_keys_from_replicated(static_cast<std::uint16_t>(threshold),
    static_cast<std::uint16_t>(n),
    my_index,
    reinterpret_cast<const std::uint8_t*>(held.data()),
    keys.m_multisig_keys.size(),
    reinterpret_cast<const std::uint8_t*>(pks.data()),
    mask_v.data(),
    mask_v.size(),
    reinterpret_cast<const std::uint8_t*>(&group_key),
    reinterpret_cast<std::uint8_t*>(&out[0]),
    out.size(),
    &out_len);
  if (r != FCMP_PP_MSIG_E_OK)
  {
    error_out = "threshold key conversion failed: " + error_string(r);
    return false;
  }
  keys_out = epee::wipeable_string(out.data(), out_len);
  return true;
}
//----------------------------------------------------------------------------------------------------------------------
bool threshold_keys_info(const epee::wipeable_string &keys,
  std::uint16_t &t,
  std::uint16_t &n,
  std::uint16_t &i,
  crypto::public_key &group_key)
{
  return FCMP_PP_MSIG_E_OK == fcmp_pp_msig_keys_info(reinterpret_cast<const std::uint8_t*>(keys.data()),
    keys.size(), &t, &n, &i, reinterpret_cast<std::uint8_t*>(&group_key));
}
//----------------------------------------------------------------------------------------------------------------------
void get_output_offset_and_y(const carrot::OutputOpeningHintVariant &opening_hint,
  const carrot::address_device &addr_dev,
  const carrot::view_incoming_key_device &k_view_dev,
  crypto::secret_key &offset_out,
  crypto::secret_key &y_out)
{
  // legacy hierarchy: k^j_subscal must be 1, otherwise x != k_s + offset
  crypto::secret_key address_extension_g, address_scalar;
  addr_dev.get_address_openings(carrot::subaddress_index_ref(opening_hint), address_extension_g, address_scalar);
  crypto::secret_key one{};
  one.data[0] = 1;
  CHECK_AND_ASSERT_THROW_MES(0 == memcmp(&address_scalar, &one, sizeof(one)),
    "FCMP++ multisig supports legacy-hierarchy multisig accounts only");
  memwipe(&address_extension_g, sizeof(address_extension_g));

  // with a zero account spend key, the full openings are exactly (offset, y)
  carrot::get_onetime_address_full_openings(opening_hint, addr_dev, /*s_view_balance_dev=*/nullptr,
    k_view_dev, crypto::null_skey, crypto::null_skey, offset_out, y_out);
}
//----------------------------------------------------------------------------------------------------------------------
crypto::key_image partial_key_image(const crypto::secret_key &k,
  const crypto::public_key &onetime_address,
  const bool use_biased_hash_to_point)
{
  crypto::ec_point hp;
  crypto::derive_key_image_generator(onetime_address, use_biased_hash_to_point, hp);
  rct::key ki;
  rct::scalarmultKey(ki, rct::pt2rct(hp), rct::sk2rct(k));
  return rct::rct2ki(ki);
}
//----------------------------------------------------------------------------------------------------------------------
crypto::key_image composite_key_image(const crypto::secret_key &offset,
  const crypto::public_key &onetime_address,
  const bool use_biased_hash_to_point,
  const std::vector<crypto::key_image> &partial_key_images)
{
  rct::key ki = rct::ki2rct(partial_key_image(offset, onetime_address, use_biased_hash_to_point));
  std::set<crypto::key_image> used;
  for (const crypto::key_image &pki : partial_key_images)
  {
    if (!used.insert(pki).second)
      continue;
    rct::addKeys(ki, ki, rct::ki2rct(pki));
  }
  return rct::rct2ki(ki);
}
//----------------------------------------------------------------------------------------------------------------------
static const std::uint8_t *keys_ptr(const sal_session_params &p)
{
  return reinterpret_cast<const std::uint8_t*>(p.keys->data());
}
static const std::uint8_t *u8(const void *p) { return reinterpret_cast<const std::uint8_t*>(p); }
//----------------------------------------------------------------------------------------------------------------------
bool sal_preprocess(const sal_session_params &p, preprocess_t &preprocess_out, crypto::secret_key &seed_out,
  std::string &error_out)
{
  preprocess_out.assign(FCMP_PP_MSIG_PREPROCESS_SIZE, '\0');
  const int r = fcmp_pp_msig_sal_preprocess(keys_ptr(p), p.keys->size(), u8(&p.offset), u8(&p.signable_tx_hash),
    u8(&p.rerandomized_output), u8(&p.y),
    reinterpret_cast<std::uint8_t*>(&preprocess_out[0]),
    reinterpret_cast<std::uint8_t*>(&seed_out));
  if (r != FCMP_PP_MSIG_E_OK)
  {
    memwipe(&seed_out, sizeof(seed_out));
    error_out = error_string(r);
    return false;
  }
  return true;
}
//----------------------------------------------------------------------------------------------------------------------
static bool flatten_others(const std::vector<std::pair<std::uint16_t, preprocess_t>> &others,
  std::vector<std::uint16_t> &idx, std::string &buf, std::string &error_out)
{
  for (const auto &o : others)
  {
    if (o.second.size() != FCMP_PP_MSIG_PREPROCESS_SIZE)
    {
      error_out = "bad preprocess size";
      return false;
    }
    idx.push_back(o.first);
    buf += o.second;
  }
  return true;
}
//----------------------------------------------------------------------------------------------------------------------
bool sal_sign(const sal_session_params &p,
  const crypto::secret_key &seed,
  const preprocess_t &own_preprocess,
  const std::vector<std::pair<std::uint16_t, preprocess_t>> &others,
  rct::key &share_out,
  std::string &error_out)
{
  std::vector<std::uint16_t> idx;
  std::string buf;
  if (own_preprocess.size() != FCMP_PP_MSIG_PREPROCESS_SIZE || !flatten_others(others, idx, buf, error_out))
  {
    if (error_out.empty()) error_out = "bad preprocess size";
    return false;
  }
  const int r = fcmp_pp_msig_sal_sign(keys_ptr(p), p.keys->size(), u8(&p.offset), u8(&p.signable_tx_hash),
    u8(&p.rerandomized_output), u8(&p.y), u8(&seed), u8(own_preprocess.data()),
    idx.size(), idx.data(), u8(buf.data()), share_out.bytes);
  if (r != FCMP_PP_MSIG_E_OK)
  {
    error_out = error_string(r);
    return false;
  }
  return true;
}
//----------------------------------------------------------------------------------------------------------------------
bool sal_complete(const sal_session_params &p,
  const crypto::secret_key &seed,
  const preprocess_t &own_preprocess,
  const std::vector<std::pair<std::uint16_t, preprocess_t>> &others,
  const std::vector<rct::key> &other_shares,
  fcmp_pp::FcmpPpSalProof &sal_proof_out,
  crypto::key_image &key_image_out,
  std::uint16_t &blamed_out,
  std::string &error_out)
{
  blamed_out = 0;
  std::vector<std::uint16_t> idx;
  std::string buf;
  if (own_preprocess.size() != FCMP_PP_MSIG_PREPROCESS_SIZE || other_shares.size() != others.size() ||
      !flatten_others(others, idx, buf, error_out))
  {
    if (error_out.empty()) error_out = "bad preprocess/share set";
    return false;
  }
  std::string shares;
  for (const rct::key &s : other_shares)
    shares.append(reinterpret_cast<const char*>(s.bytes), 32);
  sal_proof_out.assign(FCMP_PP_SAL_PROOF_SIZE_V1, 0);
  const int r = fcmp_pp_msig_sal_complete(keys_ptr(p), p.keys->size(), u8(&p.offset), u8(&p.signable_tx_hash),
    u8(&p.rerandomized_output), u8(&p.y), u8(&seed), u8(own_preprocess.data()),
    idx.size(), idx.data(), u8(buf.data()), u8(shares.data()),
    sal_proof_out.data(), reinterpret_cast<std::uint8_t*>(&key_image_out), &blamed_out);
  if (r != FCMP_PP_MSIG_E_OK)
  {
    error_out = error_string(r);
    return false;
  }
  return true;
}
//----------------------------------------------------------------------------------------------------------------------
} //namespace fcmp
} //namespace multisig
