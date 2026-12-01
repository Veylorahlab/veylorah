// Copyright (c) 2026, The Veylorah Project
//
// C++ unit tests for the wallet-side FCMP++ multisig paths (legacy-format multisig accounts):
// share announcements, threshold key derivation from real cryptonote kex output, Carrot-aware key
// images, the FROST SA/L wrappers, the anti-rollback nonce journal, stale nonce expiry and the
// tx set serialization.

#include "gtest/gtest.h"

#include "crypto/crypto.h"
#include "crypto/generators.h"
#include "fcmp_pp/prove.h"
#include "multisig/multisig_fcmp.h"
#include "ringct/rctOps.h"
#include "serialization/binary_utils.h"
#include "string_tools.h"
#include "wallet/fcmp_multisig_safety.h"
#include "wallet/fcmp_multisig_types.h"
#include "wallet/wallet2.h"
#include "wallet/wallet2_basic/wallet2_serialization.h"

#include <boost/filesystem.hpp>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <stdexcept>
#ifndef _WIN32
#include <cerrno>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace
{
struct msig_group
{
  std::uint32_t t;
  std::vector<std::unique_ptr<tools::wallet2>> wallets;
  std::vector<cryptonote::account_keys> keys;
  std::vector<crypto::public_key> signers;     // per wallet
  std::vector<crypto::public_key> sorted_signers;
  std::vector<multisig::fcmp::share_announcement> anns;
  crypto::public_key spend_pubkey;
  crypto::secret_key k_s;                       // sum of unique shares (test only)
};

std::unique_ptr<msig_group> make_group(const std::uint32_t t, const std::uint32_t n)
{
  auto g = std::make_unique<msig_group>();
  g->t = t;
  std::vector<std::string> infos;
  for (std::uint32_t i = 0; i < n; ++i)
  {
    g->wallets.emplace_back(new tools::wallet2(cryptonote::TESTNET));
    tools::wallet2 &w = *g->wallets.back();
    w.init("", boost::none, "", 0, true, epee::net_utils::ssl_support_t::e_ssl_support_disabled);
    w.set_subaddress_lookahead(1, 1);
    w.generate("", "", rct::rct2sk(rct::skGen()), true, false);
    w.enable_multisig(true);
    w.decrypt_keys("");
    infos.push_back(w.get_multisig_first_kex_msg());
    w.encrypt_keys("");
  }
  std::vector<std::string> round;
  for (auto &w : g->wallets)
    round.push_back(w->make_multisig("", infos, t));
  for (int guard = 0; guard < 10 && !g->wallets[0]->get_multisig_status().is_ready; ++guard)
  {
    std::vector<std::string> next;
    for (auto &w : g->wallets)
      next.push_back(w->exchange_multisig_keys("", round));
    round = next;
  }
  EXPECT_TRUE(g->wallets[0]->get_multisig_status().is_ready);

  std::vector<crypto::secret_key> unique;
  for (auto &w : g->wallets)
  {
    w->decrypt_keys("");
    g->keys.push_back(w->get_account().get_keys());
    g->signers.push_back(w->get_multisig_signer_public_key());
    w->encrypt_keys("");
    for (const auto &k : g->keys.back().m_multisig_keys)
      if (std::find(unique.begin(), unique.end(), k) == unique.end())
        unique.push_back(k);
  }
  g->k_s = crypto::null_skey;
  for (const auto &k : unique)
    sc_add(to_bytes(g->k_s), to_bytes(g->k_s), to_bytes(k));
  g->spend_pubkey = g->keys[0].m_account_address.m_spend_public_key;
  g->sorted_signers = g->signers;
  std::sort(g->sorted_signers.begin(), g->sorted_signers.end());
  for (std::size_t i = 0; i < n; ++i)
    g->anns.push_back(multisig::fcmp::make_share_announcement(g->keys[i], g->signers[i]));
  return g;
}

epee::wipeable_string derive(const msig_group &g, std::size_t i, std::uint16_t &idx)
{
  epee::wipeable_string out;
  std::string err;
  EXPECT_TRUE(multisig::fcmp::derive_threshold_keys(g.keys[i], g.t, g.sorted_signers, g.signers[i], g.anns, out, err)) << err;
  std::uint16_t t, n;
  crypto::public_key gk;
  EXPECT_TRUE(multisig::fcmp::threshold_keys_info(out, t, n, idx, gk));
  EXPECT_EQ(gk, g.spend_pubkey);
  return out;
}

// The file magic is everything up to and including the first 0x01 byte of an export.
std::string sync_info_magic(const cryptonote::blobdata &blob)
{
  const std::size_t end = blob.find('\001');
  if (end == std::string::npos)
    throw std::runtime_error("bad multisig export magic");
  return blob.substr(0, end + 1);
}

cryptonote::blobdata export_sync_info(tools::wallet2 &wallet)
{
  wallet.decrypt_keys("");
  try
  {
    cryptonote::blobdata blob = wallet.export_multisig();
    wallet.encrypt_keys("");
    return blob;
  }
  catch (...)
  {
    wallet.encrypt_keys("");
    throw;
  }
}

std::string decrypt_sync_info(tools::wallet2 &wallet, const cryptonote::blobdata &blob)
{
  const std::string magic = sync_info_magic(blob);
  wallet.decrypt_keys("");
  try
  {
    std::string plaintext = wallet.decrypt_with_view_secret_key(blob.substr(magic.size()));
    wallet.encrypt_keys("");
    return plaintext;
  }
  catch (...)
  {
    wallet.encrypt_keys("");
    throw;
  }
}

cryptonote::blobdata encrypt_sync_info(tools::wallet2 &wallet, const std::string &magic, const std::string &plaintext)
{
  wallet.decrypt_keys("");
  try
  {
    cryptonote::blobdata blob = magic + wallet.encrypt_with_view_secret_key(plaintext);
    wallet.encrypt_keys("");
    return blob;
  }
  catch (...)
  {
    wallet.encrypt_keys("");
    throw;
  }
}

// The sync record of wallet `source`, with its legacy body replaced by one row that names
// `body_signer`. With `resign` the record is signed again by `source`; without it the old
// signature is kept, so it no longer matches.
cryptonote::blobdata sync_info_with_body(const msig_group &g, const std::size_t source,
  const std::size_t body_signer, const bool resign)
{
  const cryptonote::blobdata original = export_sync_info(*g.wallets.at(source));
  const std::string plaintext = decrypt_sync_info(*g.wallets.front(), original);
  const std::string marker(VEYLORAH_FCMP_MULTISIG_INFO_EXT);
  const std::size_t header_size = 3 * sizeof(crypto::public_key);
  const std::size_t ext_pos = plaintext.find(marker, header_size);
  if (ext_pos == std::string::npos || plaintext.size() < ext_pos + marker.size() + sizeof(crypto::signature))
    throw std::runtime_error("bad multisig info extension");

  tools::wallet2::multisig_info row{};
  row.m_signer = g.signers.at(body_signer);
  std::vector<tools::wallet2::multisig_info> rows{row};
  std::string body;
  if (!::serialization::dump_binary(rows, body))
    throw std::runtime_error("failed to serialize multisig test body");

  const std::size_t old_signature_pos = plaintext.size() - sizeof(crypto::signature);
  std::string transcript = plaintext.substr(0, header_size) + body +
    plaintext.substr(ext_pos, old_signature_pos - ext_pos);
  if (resign)
  {
    crypto::signature signature;
    crypto::generate_signature(multisig::fcmp::sync_info_message(transcript), g.signers.at(source),
      g.keys.at(source).m_spend_secret_key, signature);
    transcript.append(reinterpret_cast<const char*>(&signature), sizeof(signature));
  }
  else
    transcript.append(plaintext, old_signature_pos, sizeof(crypto::signature));
  return encrypt_sync_info(*g.wallets.front(), sync_info_magic(original), transcript);
}

crypto::key_image x_times_hp(const crypto::secret_key &x, const crypto::public_key &O, bool biased)
{
  return multisig::fcmp::partial_key_image(x, O, biased);
}

std::string fresh_dir()
{
  const auto p = boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("vey-fcmp-msig-%%%%-%%%%");
  boost::filesystem::create_directories(p);
  return p.string();
}

#ifndef _WIN32
bool write_all(const int fd, const void *data, std::size_t size)
{
  const char *next = static_cast<const char *>(data);
  while (size)
  {
    const ssize_t written = ::write(fd, next, size);
    if (written < 0 && errno == EINTR)
      continue;
    if (written <= 0)
      return false;
    next += written;
    size -= static_cast<std::size_t>(written);
  }
  return true;
}

bool read_one(const int fd, unsigned char &value)
{
  for (;;)
  {
    const ssize_t count = ::read(fd, &value, 1);
    if (count < 0 && errno == EINTR)
      continue;
    return count == 1;
  }
}
#endif
} //namespace

TEST(veylorah_fcmp_multisig, threshold_keys_from_real_kex)
{
  for (const auto &tn : std::vector<std::pair<int,int>>{{2, 2}, {2, 3}, {3, 5}})
  {
    auto g = make_group(tn.first, tn.second);
    // the replicated shares sum to the account spend key
    crypto::public_key pk;
    ASSERT_TRUE(crypto::secret_key_to_public_key(g->k_s, pk));
    EXPECT_EQ(pk, g->spend_pubkey);
    std::set<std::uint16_t> indices;
    for (std::size_t i = 0; i < g->wallets.size(); ++i)
    {
      std::uint16_t idx = 0;
      derive(*g, i, idx);
      indices.insert(idx);
    }
    EXPECT_EQ(indices.size(), g->wallets.size()) << tn.first << "-of-" << tn.second;
  }
}

TEST(veylorah_fcmp_multisig, share_announcement_roundtrip_and_tamper)
{
  auto g = make_group(2, 3);
  multisig::fcmp::share_announcement a = g->anns[0];
  std::string blob, err;
  ASSERT_TRUE(::serialization::dump_binary(a, blob));
  multisig::fcmp::share_announcement b;
  ASSERT_TRUE(::serialization::parse_binary(blob, b));   // vector<signature> sizing regression
  EXPECT_EQ(b.share_pubkeys, a.share_pubkeys);
  EXPECT_TRUE(multisig::fcmp::verify_share_announcement(b, g->spend_pubkey, err)) << err;
  EXPECT_FALSE(::serialization::parse_binary(blob.substr(0, blob.size() - 1), b));

  auto bad = a; bad.proofs[0].c.data[0] ^= 1;
  EXPECT_FALSE(multisig::fcmp::verify_share_announcement(bad, g->spend_pubkey, err));
  bad = a; bad.signer = g->signers[1];                       // proof bound to the signer
  EXPECT_FALSE(multisig::fcmp::verify_share_announcement(bad, g->spend_pubkey, err));
  EXPECT_FALSE(multisig::fcmp::verify_share_announcement(a, rct::rct2pk(rct::pkGen()), err)); // bound to account
  bad = a; bad.share_pubkeys.push_back(a.share_pubkeys[0]); bad.proofs.push_back(a.proofs[0]);
  EXPECT_FALSE(multisig::fcmp::verify_share_announcement(bad, g->spend_pubkey, err));        // duplicate
}

TEST(veylorah_fcmp_multisig, sync_info_authenticated_roundtrip)
{
  auto g = make_group(2, 3);
  const cryptonote::blobdata from_one = export_sync_info(*g->wallets[1]);
  const cryptonote::blobdata from_two = export_sync_info(*g->wallets[2]);
  tools::wallet2 &target = *g->wallets[0];
  target.decrypt_keys("");
  EXPECT_EQ(target.import_multisig({from_one}, false), 0u);
  EXPECT_FALSE(target.fcmp_multisig_keys_ready());
  EXPECT_EQ(target.import_multisig({from_two}, false), 0u);
  EXPECT_TRUE(target.fcmp_multisig_keys_ready());
  target.encrypt_keys("");
}

TEST(veylorah_fcmp_multisig, sync_info_requires_authenticated_extension)
{
  // a record with the extension, and so the signature, cut off
  auto g = make_group(2, 3);
  const cryptonote::blobdata original = export_sync_info(*g->wallets[1]);
  std::string plaintext = decrypt_sync_info(*g->wallets[0], original);
  const std::size_t ext_pos = plaintext.find(VEYLORAH_FCMP_MULTISIG_INFO_EXT,
    3 * sizeof(crypto::public_key));
  ASSERT_NE(ext_pos, std::string::npos);
  plaintext.resize(ext_pos);
  const cryptonote::blobdata unsigned_blob = encrypt_sync_info(*g->wallets[0], sync_info_magic(original), plaintext);

  tools::wallet2 &target = *g->wallets[0];
  target.decrypt_keys("");
  EXPECT_ANY_THROW(target.import_multisig({unsigned_blob}, false));
  target.encrypt_keys("");
}

TEST(veylorah_fcmp_multisig, sync_info_signature_binds_legacy_body)
{
  // the body is changed and the old signature kept
  auto g = make_group(2, 3);
  const cryptonote::blobdata changed_body = sync_info_with_body(*g, 1, 1, false);
  tools::wallet2 &target = *g->wallets[0];
  target.decrypt_keys("");
  EXPECT_ANY_THROW(target.import_multisig({changed_body}, false));
  target.encrypt_keys("");
}

TEST(veylorah_fcmp_multisig, sync_info_requires_matching_identity)
{
  // signer 1 signs a record whose body claims to come from signer 2
  auto g = make_group(2, 3);
  const cryptonote::blobdata mismatched = sync_info_with_body(*g, 1, 2, true);
  tools::wallet2 &target = *g->wallets[0];
  target.decrypt_keys("");
  EXPECT_ANY_THROW(target.import_multisig({mismatched}, false));
  target.encrypt_keys("");
}

TEST(veylorah_fcmp_multisig, sync_info_duplicate_body_is_atomic)
{
  auto g = make_group(2, 3);
  const cryptonote::blobdata from_one = sync_info_with_body(*g, 1, 1, true);
  const cryptonote::blobdata duplicate_body = sync_info_with_body(*g, 2, 1, true);
  const cryptonote::blobdata valid_from_two = export_sync_info(*g->wallets[2]);
  tools::wallet2 &target = *g->wallets[0];
  target.decrypt_keys("");
  EXPECT_ANY_THROW(target.import_multisig({from_one, duplicate_body}, false));
  EXPECT_EQ(target.import_multisig({valid_from_two}, false), 0u);
  EXPECT_FALSE(target.fcmp_multisig_keys_ready()); // the failed import kept nothing from signer one
  target.encrypt_keys("");
}

TEST(veylorah_fcmp_multisig, derive_rejects_bad_share_sets)
{
  auto g = make_group(2, 3);
  epee::wipeable_string out;
  std::string err;
  auto anns = g->anns; anns.pop_back();
  EXPECT_FALSE(multisig::fcmp::derive_threshold_keys(g->keys[0], 2, g->sorted_signers, g->signers[0], anns, out, err));
  // a signer announces an extra (validly proven) key it does not share with anyone
  anns = g->anns;
  cryptonote::account_keys fake = g->keys[1];
  fake.m_multisig_keys.push_back(rct::rct2sk(rct::skGen()));
  anns[1] = multisig::fcmp::make_share_announcement(fake, g->signers[1]);
  EXPECT_FALSE(multisig::fcmp::derive_threshold_keys(g->keys[0], 2, g->sorted_signers, g->signers[0], anns, out, err));
  // announcements from another multisig account
  auto other = make_group(2, 3);
  EXPECT_FALSE(multisig::fcmp::derive_threshold_keys(g->keys[0], 2, g->sorted_signers, g->signers[0], other->anns, out, err));
}

TEST(veylorah_fcmp_multisig, composite_key_image_biased_and_unbiased)
{
  auto g = make_group(2, 3);
  const crypto::secret_key offset = rct::rct2sk(rct::skGen());
  crypto::secret_key x;
  sc_add(to_bytes(x), to_bytes(g->k_s), to_bytes(offset));
  const crypto::public_key O = rct::rct2pk(rct::pkGen());
  for (const bool biased : {true, false})
  {
    std::vector<crypto::key_image> pkis;
    for (const auto &k : g->keys)
      for (const auto &s : k.m_multisig_keys)
        pkis.push_back(multisig::fcmp::partial_key_image(s, O, biased));  // shares held twice: deduplicated
    EXPECT_EQ(multisig::fcmp::composite_key_image(offset, O, biased, pkis), x_times_hp(x, O, biased));
  }
  // biased Hp equals the CLSAG-era key image
  crypto::key_image legacy;
  crypto::generate_key_image(O, x, legacy);
  EXPECT_EQ(legacy, x_times_hp(x, O, true));
}

namespace
{
struct spend
{
  crypto::secret_key offset, y;
  crypto::public_key O;
  bool biased;
  FcmpRerandomizedOutputCompressed rerand;
  crypto::hash hash;
  crypto::key_image expected_L;
};

spend make_spend(const msig_group &g, bool biased)
{
  spend s;
  s.offset = rct::rct2sk(rct::skGen());
  s.y = biased ? crypto::null_skey : rct::rct2sk(rct::skGen());
  s.biased = biased;
  crypto::secret_key x;
  sc_add(to_bytes(x), to_bytes(g.k_s), to_bytes(s.offset));
  rct::key O = rct::scalarmultBase(rct::sk2rct(x));
  rct::addKeys(O, O, rct::scalarmultKey(rct::pk2rct(crypto::get_T()), rct::sk2rct(s.y)));
  s.O = rct::rct2pk(O);
  const crypto::ec_point C = rct::rct2pt(rct::pkGen());
  s.rerand = fcmp_pp::rerandomize_output(s.O, C, biased);
  s.hash = crypto::rand<crypto::hash>();
  s.expected_L = x_times_hp(x, s.O, biased);
  return s;
}

using others_t = std::vector<std::pair<std::uint16_t, std::string>>;
} //namespace

TEST(veylorah_fcmp_multisig, sal_every_subset_2of3_and_3of5)
{
  for (const auto &tn : std::vector<std::pair<int,int>>{{2, 3}, {3, 5}})
  {
    auto g = make_group(tn.first, tn.second);
    const std::size_t n = g->wallets.size();
    std::vector<epee::wipeable_string> keys(n);
    std::vector<std::uint16_t> idx(n);
    for (std::size_t i = 0; i < n; ++i)
      keys[i] = derive(*g, i, idx[i]);
    std::vector<bool> sel(n, false);
    std::fill(sel.begin(), sel.begin() + tn.first, true);
    int subsets = 0;
    do
    {
      std::vector<std::size_t> S;
      for (std::size_t i = 0; i < n; ++i) if (sel[i]) S.push_back(i);
      const spend sp = make_spend(*g, subsets % 2 == 0);
      std::vector<std::string> pre(n);
      std::vector<crypto::secret_key> seed(n);
      std::string err;
      for (std::size_t i : S)
      {
        multisig::fcmp::sal_session_params p{&keys[i], sp.offset, sp.hash, sp.rerand, sp.y};
        ASSERT_TRUE(multisig::fcmp::sal_preprocess(p, pre[i], seed[i], err)) << err;
      }
      auto others_of = [&](std::size_t me){ others_t o; for (std::size_t j : S) if (j != me) o.emplace_back(idx[j], pre[j]); return o; };
      std::vector<rct::key> shares(n);
      for (std::size_t k = 0; k + 1 < S.size(); ++k)
      {
        const std::size_t i = S[k];
        multisig::fcmp::sal_session_params p{&keys[i], sp.offset, sp.hash, sp.rerand, sp.y};
        ASSERT_TRUE(multisig::fcmp::sal_sign(p, seed[i], pre[i], others_of(i), shares[i], err)) << err;
      }
      const std::size_t fin = S.back();
      multisig::fcmp::sal_session_params p{&keys[fin], sp.offset, sp.hash, sp.rerand, sp.y};
      const others_t o = others_of(fin);
      std::vector<rct::key> os;
      for (const auto &e : o) for (std::size_t j : S) if (idx[j] == e.first) os.push_back(shares[j]);
      fcmp_pp::FcmpPpSalProof proof;
      crypto::key_image L;
      std::uint16_t blamed = 0;
      ASSERT_TRUE(multisig::fcmp::sal_complete(p, seed[fin], pre[fin], o, os, proof, L, blamed, err)) << err;
      EXPECT_EQ(L, sp.expected_L);
      EXPECT_TRUE(fcmp_pp::verify_sal(sp.hash, sp.rerand.input, L, proof));
      // a tampered share is blamed on its signer
      std::vector<rct::key> bad = os; bad[0].bytes[0] ^= 1;
      EXPECT_FALSE(multisig::fcmp::sal_complete(p, seed[fin], pre[fin], o, bad, proof, L, blamed, err));
      EXPECT_EQ(blamed, o[0].first);
      ++subsets;
    } while (std::prev_permutation(sel.begin(), sel.end()));
    EXPECT_EQ(subsets, tn.second == 3 ? 3 : 10);
  }
}

TEST(veylorah_fcmp_multisig, sal_refuses_wrong_offset_and_foreign_seed)
{
  auto g = make_group(2, 3);
  std::uint16_t i0, i1;
  auto k0 = derive(*g, 0, i0);
  auto k1 = derive(*g, 1, i1);
  spend sp = make_spend(*g, false);
  std::string pre0, pre1, err;
  crypto::secret_key s0, s1;
  spend wrong = sp; sc_add(to_bytes(wrong.offset), to_bytes(wrong.offset), to_bytes(wrong.offset));
  multisig::fcmp::sal_session_params pw{&k0, wrong.offset, sp.hash, sp.rerand, sp.y};
  EXPECT_FALSE(multisig::fcmp::sal_preprocess(pw, pre0, s0, err));   // opening check: wrong key image
  multisig::fcmp::sal_session_params p0{&k0, sp.offset, sp.hash, sp.rerand, sp.y};
  multisig::fcmp::sal_session_params p1{&k1, sp.offset, sp.hash, sp.rerand, sp.y};
  ASSERT_TRUE(multisig::fcmp::sal_preprocess(p0, pre0, s0, err));
  ASSERT_TRUE(multisig::fcmp::sal_preprocess(p1, pre1, s1, err));
  rct::key share;
  // a stored seed replayed for another transaction hash
  multisig::fcmp::sal_session_params other{&k0, sp.offset, crypto::rand<crypto::hash>(), sp.rerand, sp.y};
  EXPECT_FALSE(multisig::fcmp::sal_sign(other, s0, pre0, {{i1, pre1}}, share, err));
  // somebody else's seed with my commitment
  EXPECT_FALSE(multisig::fcmp::sal_sign(p0, s1, pre0, {{i1, pre1}}, share, err));
  EXPECT_TRUE(multisig::fcmp::sal_sign(p0, s0, pre0, {{i1, pre1}}, share, err)) << err;
}

TEST(veylorah_fcmp_multisig, nonce_journal_blocks_rollback)
{
  using namespace tools::wallet::fcmp_safety;
  const std::string dir = fresh_dir();
  const std::vector<std::string> paths{dir + "/wallet.fcmp-msig-journal", dir + "/user/abc.journal"};
  const crypto::public_key signer = rct::rct2pk(rct::pkGen());
  const crypto::hash h = crypto::rand<crypto::hash>();
  const crypto::public_key ota = rct::rct2pk(rct::pkGen());
  const std::string pre(256, '\x07');
  const crypto::hash id = journal_entry_id(signer, h, ota, pre);
  EXPECT_NE(id, journal_entry_id(signer, h, ota, std::string(256, '\x08')));
  std::string err;

  // the wallet holds a nonce record; a backup of it is taken
  tools::wallet::fcmp_msig_state state;
  tools::wallet::fcmp_msig_nonce_record rec{h, ota, pre, rct::rct2sk(rct::skGen()), 10};
  rec.usable_in_current_process = true;
  state.nonces.push_back(rec);
  const tools::wallet::fcmp_msig_state backup = state;

  // first use: atomically check and journal it, then consume
  bool already_used = false;
  ASSERT_TRUE(journal_check_and_append(paths, {id}, already_used, err)) << err;
  EXPECT_FALSE(already_used);
  state.nonces.clear();

  // the wallet is restored from the backup: the record is back, but the journal refuses it
  state = backup;
  ASSERT_EQ(state.nonces.size(), 1u);
  EXPECT_TRUE(journal_contains(paths, journal_entry_id(signer, state.nonces[0].signable_tx_hash,
    state.nonces[0].onetime_address, state.nonces[0].preprocess), err));
  EXPECT_TRUE(err.empty());
  EXPECT_FALSE(journal_check_and_append(paths, {id}, already_used, err));
  EXPECT_TRUE(already_used);
  EXPECT_TRUE(err.empty());

  // the wallet-side journal restored too (whole directory backup): the per-user journal still refuses
  boost::filesystem::remove(paths[0]);
  EXPECT_TRUE(journal_contains(paths, id, err));

  // duplicate ids are rejected before either copy is written
  const crypto::hash unused_id = crypto::rand<crypto::hash>();
  err.clear();
  EXPECT_FALSE(journal_check_and_append(paths, {unused_id, unused_id}, already_used, err));
  EXPECT_FALSE(already_used);
  EXPECT_NE(err.find("duplicate"), std::string::npos);
  err.clear();
  EXPECT_FALSE(journal_contains(paths, unused_id, err));

  // fail closed: unreadable / foreign journal, unwritable location
  { std::ofstream f(dir + "/foreign"); f << "something else\n"; }
  EXPECT_TRUE(journal_contains({dir + "/foreign"}, id, err));
  EXPECT_FALSE(err.empty());
  err.clear();
  EXPECT_FALSE(journal_append({dir + "/foreign/sub/journal"}, {id}, err));   // parent is a regular file
  EXPECT_FALSE(err.empty());
  EXPECT_FALSE(journal_append({}, {id}, err));
  boost::filesystem::remove_all(dir);
}

#ifndef _WIN32
// Three copies of one wallet, each with its own journal and all sharing the account journal, try
// to record the same nonce at the same moment. Exactly one may succeed.
TEST(veylorah_fcmp_multisig, nonce_journal_claim_is_cross_process)
{
  using namespace tools::wallet::fcmp_safety;
  static constexpr std::size_t process_count = 3;
  const std::string dir = fresh_dir();
  const std::string shared_journal = dir + "/shared/account.journal";
  const crypto::hash id = crypto::rand<crypto::hash>();
  int release_pipe[2];
  int result_pipe[2];
  if (::pipe(release_pipe) != 0)
  {
    boost::filesystem::remove_all(dir);
    FAIL() << "cannot create release pipe";
    return;
  }
  if (::pipe(result_pipe) != 0)
  {
    ::close(release_pipe[0]);
    ::close(release_pipe[1]);
    boost::filesystem::remove_all(dir);
    FAIL() << "cannot create result pipe";
    return;
  }

  std::vector<pid_t> children;
  bool fork_failed = false;
  for (std::size_t i = 0; i < process_count; ++i)
  {
    const pid_t child = ::fork();
    if (child < 0)
    {
      fork_failed = true;
      break;
    }
    if (child == 0)
    {
      ::close(release_pipe[1]);
      ::close(result_pipe[0]);
      unsigned char release = 0;
      if (!read_one(release_pipe[0], release))
        ::_exit(10);
      const std::vector<std::string> paths{
        dir + "/wallet-" + std::to_string(i) + ".fcmp-msig-journal", shared_journal};
      bool already_used = false;
      std::string error;
      const bool claimed = journal_check_and_append(paths, {id}, already_used, error);
      const bool lock_contended = error.find("cannot lock shared nonce journal") != std::string::npos;
      const unsigned char result = claimed ? 1 : (already_used ? 2 : (lock_contended ? 3 : 4));
      const bool sent = write_all(result_pipe[1], &result, sizeof(result));
      ::close(release_pipe[0]);
      ::close(result_pipe[1]);
      ::_exit(sent ? 0 : 11);
    }
    children.push_back(child);
  }

  ::close(release_pipe[0]);
  ::close(result_pipe[1]);
  const std::vector<unsigned char> releases(children.size(), 1);
  const bool released = write_all(release_pipe[1], releases.data(), releases.size());
  ::close(release_pipe[1]);

  std::vector<unsigned char> results;
  for (std::size_t i = 0; i < children.size(); ++i)
  {
    unsigned char result = 0;
    if (read_one(result_pipe[0], result))
      results.push_back(result);
  }
  ::close(result_pipe[0]);

  std::vector<int> statuses(children.size(), -1);
  for (std::size_t i = 0; i < children.size(); ++i)
    if (::waitpid(children[i], &statuses[i], 0) < 0)
      statuses[i] = -1;

  EXPECT_FALSE(fork_failed);
  EXPECT_TRUE(released);
  EXPECT_EQ(children.size(), process_count);
  EXPECT_EQ(results.size(), process_count);
  for (const int status : statuses)
  {
    EXPECT_NE(status, -1);
    if (status != -1)
      EXPECT_TRUE(WIFEXITED(status));
    if (status != -1 && WIFEXITED(status))
      EXPECT_EQ(WEXITSTATUS(status), 0);
  }
  // one records the nonce; the others either see it recorded or find the journal locked
  EXPECT_EQ(std::count(results.begin(), results.end(), 1), 1);
  EXPECT_EQ(std::count(results.begin(), results.end(), 2) +
    std::count(results.begin(), results.end(), 3), process_count - 1);
  EXPECT_EQ(std::count(results.begin(), results.end(), 4), 0);
  std::string error;
  EXPECT_TRUE(journal_contains({shared_journal}, id, error)) << error;
  std::ifstream journal(shared_journal);
  const std::string needle = epee::string_tools::pod_to_hex(id);
  EXPECT_EQ(std::count(std::istream_iterator<std::string>(journal), std::istream_iterator<std::string>(), needle), 1);
  boost::filesystem::remove_all(dir);
}
#endif

TEST(veylorah_fcmp_multisig, signing_batch_requires_unique_nonce_targets)
{
  using namespace tools::wallet;
  auto make_tx = []{
    fcmp_msig_tx tx;
    tx.signable_tx_hash = crypto::rand<crypto::hash>();
    fcmp_msig_input in;
    in.onetime_address = rct::rct2pk(rct::pkGen());
    in.key_image = rct::rct2ki(rct::pkGen());
    tx.inputs.push_back(in);
    return tx;
  };
  fcmp_msig_tx_set set;
  set.txs = {make_tx(), make_tx()};
  std::string err;
  EXPECT_TRUE(fcmp_safety::validate_unique_signing_batch(set, err));
  EXPECT_TRUE(err.empty());

  auto duplicate = set;
  duplicate.txs[1].signable_tx_hash = duplicate.txs[0].signable_tx_hash;
  EXPECT_FALSE(fcmp_safety::validate_unique_signing_batch(duplicate, err));
  EXPECT_NE(err.find("transaction hash"), std::string::npos);

  duplicate = set;
  duplicate.txs[1] = duplicate.txs[0];
  duplicate.txs[1].inputs[0].preprocesses.push_back(std::string(256, 'x'));
  EXPECT_FALSE(fcmp_safety::validate_unique_signing_batch(duplicate, err));
  EXPECT_NE(err.find("transaction hash"), std::string::npos);

  duplicate = set;
  duplicate.txs[1].inputs[0].key_image = duplicate.txs[0].inputs[0].key_image;
  EXPECT_FALSE(fcmp_safety::validate_unique_signing_batch(duplicate, err));
  EXPECT_NE(err.find("key image"), std::string::npos);

  duplicate = set;
  duplicate.txs[1].inputs[0].onetime_address = duplicate.txs[0].inputs[0].onetime_address;
  EXPECT_FALSE(fcmp_safety::validate_unique_signing_batch(duplicate, err));
  EXPECT_NE(err.find("one-time address"), std::string::npos);
}

TEST(veylorah_fcmp_multisig, stale_nonce_expiry)
{
  using namespace tools::wallet::fcmp_safety;
  tools::wallet::fcmp_msig_state state;
  const crypto::public_key live = rct::rct2pk(rct::pkGen()), dead = rct::rct2pk(rct::pkGen());
  auto rec = [&](const crypto::public_key &o, std::uint64_t h){
    tools::wallet::fcmp_msig_nonce_record result{
      crypto::rand<crypto::hash>(), o, std::string(256, 'p'), rct::rct2sk(rct::skGen()), h};
    result.usable_in_current_process = true;
    return result;
  };
  state.nonces = {rec(live, 100), rec(live, 900), rec(dead, 950), rec(live, 1000)};
  const auto is_live = [&](const crypto::public_key &o){ return o == live; };
  EXPECT_EQ(purge_stale_nonces(state, 1000, NONCE_MAX_AGE_BLOCKS, is_live), 2u);  // too old + spent output
  ASSERT_EQ(state.nonces.size(), 2u);
  EXPECT_EQ(state.nonces[0].created_height, 900u);
  EXPECT_EQ(state.nonces[1].created_height, 1000u);
  EXPECT_EQ(purge_stale_nonces(state, 1000 + NONCE_MAX_AGE_BLOCKS, NONCE_MAX_AGE_BLOCKS, is_live), 1u);
  EXPECT_EQ(purge_stale_nonces(state, 1000 + NONCE_MAX_AGE_BLOCKS + 1, NONCE_MAX_AGE_BLOCKS, is_live), 1u);
  EXPECT_TRUE(state.nonces.empty());
}

TEST(veylorah_fcmp_multisig, restored_nonce_is_not_usable)
{
  using namespace tools::wallet;
  fcmp_msig_nonce_record rec{crypto::rand<crypto::hash>(), rct::rct2pk(rct::pkGen()),
    std::string(256, 'p'), rct::rct2sk(rct::skGen()), 100};
  rec.usable_in_current_process = true;
  fcmp_msig_state state;
  state.nonces.push_back(rec);

  std::string blob;
  ASSERT_TRUE(::serialization::dump_binary(state, blob));

  // Read into an object whose record is marked usable too: reading must clear the mark itself
  // and not rely on a freshly built object.
  fcmp_msig_state restored = state;
  ASSERT_TRUE(::serialization::parse_binary(blob, restored));
  ASSERT_EQ(restored.nonces.size(), 1u);
  EXPECT_FALSE(restored.nonces[0].usable_in_current_process);

  const auto output_live = [](const crypto::public_key &){ return true; };
  EXPECT_EQ(fcmp_safety::purge_stale_nonces(restored, 100, fcmp_safety::NONCE_MAX_AGE_BLOCKS,
    output_live), 1u);
  EXPECT_TRUE(restored.nonces.empty());

  // the record that never left this process is kept
  EXPECT_EQ(fcmp_safety::purge_stale_nonces(state, 100, fcmp_safety::NONCE_MAX_AGE_BLOCKS,
    output_live), 0u);
  EXPECT_EQ(state.nonces.size(), 1u);
}

TEST(veylorah_fcmp_multisig, tx_set_serialization)
{
  tools::wallet::fcmp_msig_tx_set set;
  set.proposer = 2;
  set.threshold = 2;
  tools::wallet::fcmp_msig_tx tx;
  tx.signable_tx_hash = crypto::rand<crypto::hash>();
  tools::wallet::fcmp_msig_input in;
  in.onetime_address = rct::rct2pk(rct::pkGen());
  in.rerandomized_output = std::string(256, 'r');
  in.preprocess_signers = {2};
  in.preprocesses = {std::string(256, 'q')};
  tx.inputs.push_back(in);
  set.txs.push_back(tx);
  std::string blob;
  ASSERT_TRUE(::serialization::dump_binary(set, blob));
  tools::wallet::fcmp_msig_tx_set back;
  ASSERT_TRUE(::serialization::parse_binary(blob, back));
  EXPECT_EQ(back.proposer, 2);
  EXPECT_EQ(back.txs.at(0).inputs.at(0).preprocesses.at(0), std::string(256, 'q'));
  EXPECT_FALSE(::serialization::parse_binary(blob.substr(0, blob.size() - 3), back));
  std::string bad = blob; bad[1] ^= 1;                       // magic
  EXPECT_FALSE(::serialization::parse_binary(bad, back));
}
