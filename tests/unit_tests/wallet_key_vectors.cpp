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

// Keys and addresses of existing wallets, fixed against the output of an earlier build.
//
// Every expected value below was printed by the wallet programs of the testnet-unified
// branch as it was before curve25519-dalek 5 (veylorah-wallet-cli and veylorah-wallet-rpc
// opening wallets they had created: seed, spend and view keys, addresses and subaddresses,
// post-quantum seed and address). A change of any dependency that alters what a seed
// derives fails here.

#include "gtest/gtest.h"

#include <array>
#include <string>

#include "common/util.h"
#include "cryptonote_basic/cryptonote_basic_impl.h"
#include "mnemonics/electrum-words.h"
#include "string_tools.h"
#include "wallet/wallet2.h"
#include "pq/pq_rust/veylorah_pq_wallet.h"

namespace
{
  // An ordinary wallet: the seed encodes the spend secret.
  const char STD_SEED[] = "gables paradise maximum getting rhino otter jubilee cement dusted sowed elope vaults "
    "fuel gossip abnormal organs rounded rockets much seeded shelter pumpkins aspire begun paradise";
  const char STD_SPEND_SECRET[] = "c140a9e2758680e88fddce1350e3fdae6c115da72a21d6febc5d3d02d5967707";
  const char STD_SPEND_PUBLIC[] = "38158f8dfe2052e450219b293e2d1eb21439fc786bbdb6e1aac4790953d704f8";
  const char STD_VIEW_SECRET[] = "e906279d4bef6c3dbaff01bc694f3356530b50fb70601e266b2d5b7873b8cd02";
  const char STD_VIEW_PUBLIC[] = "7bcc08a21d6582be85956d819598f71b2dd342467596d9706bb27bb3fe69ee64";
  const char STD_MAINNET_ADDRESS[] = "Mn5gNZRaMmbfBvVMJ8eDeuWnbBxsLDUXFekFgfAskVtFiZbvAD2LNQHYsJQxwrBqCS5YftCc3NrVNKod3rYSf3j3CKqMciN";

  // A hash-rooted account: the seed encodes the master secret s_m.
  const char HR_SEED[] = "geometry hunter cobra mime natural terminal gels eject feel ionic reinvest upbeat "
    "pliers sincerely skew elapse wise enhanced duke bluntly licks square pruned dialect ionic";
  const char HR_GENERATE_IMAGE_SECRET[] = "4b45946029b6ef34097006d8893908d0d4cf32fc234254aaa1b7cc25956a3c03";
  const char HR_SPEND_PUBLIC[] = "a1fa7727805905b0c97b19213cfdda91a062e2a52aae2bd74d8a6f181303f681";
  const char HR_VIEW_SECRET[] = "61300834db2e1f68c0cddf94b5787e611cbdd60bcf632ee6c03d0dad1fffa202";
  const char HR_VIEW_PUBLIC[] = "165716646b71d858e2ae42cdb2b04bb9234e4276488f8de4df8df9ca11a67e57";

  struct subaddress_vector
  {
    uint32_t major, minor;
    const char *address; // test network
  };

  const subaddress_vector STD_TESTNET[] = {
    {0, 0, "MGyfL8y6Xy3fBvVMJ8eDeuWnbBxsLDUXFekFgfAskVtFiZbvAD2LNQHYsJQxwrBqCS5YftCc3NrVNKod3rYSf3j3CMWBDqm"},
    {0, 1, "Md2eQTkyPLHMDBruJR5dmhcoSPkJX4tCR7JbCk6Ud3wrS5e3xTZVsDqLXZKYn2iRdfQz8HkD8mdtj4BZxzUSDSHUMf2f1cH"},
    {0, 2, "Mh9AfzYcyC1MAz3vdBGPy2ff5TH8Qg6PH7w5tfwv8m164W69Jgj3yxKXy8w7bVZkq9dZwjYk6pX88if4UV5JD7dD4QstgMR"},
    {0, 3, "MaeKTN4Jp3X8m1BGuYRorbfuqcxi5SGVAVbukWzxQhfohQNhUJCZEHMcyr48vGhZucJVCe72sBNkPHd8XmG85MJJNd4eN5i"},
    {0, 4, "MbKunC9rjLb4SyFAXQ7FByUPmFChyWog6DrAY6BcvR6aCVpGtqEwzQQKGWRLsyKdXxdLBvK1bdmtd1G9ddtqmZiV1UX45UY"},
    {1, 0, "MheFgHswv25EAkegVJM5Uy2cijuqnnprA4K8SPC7zvZaLgSQgVgqP48iWoUCst7t8qhjdW4SorBDENr95QXhT6UR6pkA7WV"},
    {1, 1, "MhHZ1x24UAoKkQnpHJ56GFgEutDoBVPMNWn53k97seFdJG4W8zupL9CFubZARwyUk52q3oxsVWzrb7RtFphg2wvWJQYB1Ny"},
  };

  const subaddress_vector HR_TESTNET[] = {
    {0, 0, "MLzQmpTsVSUWa4ELNMxYwBRMm49LcHtJNd1i3vrw3QEyNbJsjZq7WL7FsJRbnrdUPtXy53N7jedK2fHMj2iiYTxRAtFmmxE"},
    {0, 1, "MbqY7RaDev2icinEXiGAp1fN9yUyYft8yUHGdt2uWJqxPhkgZ64Er6aeEfeApoRvcN49dmrjkskjfYz7tP7WCFisHjHE7SD"},
    {0, 2, "MbfqXZCXm4GQZYSH38vaZf6osHM56YPcW6Cpy5dDSotWE8NcsaNaiEEREtt8rRaGTSgEEuAbBus4Z5atVAwASXATRHdhV6D"},
    {1, 0, "Mdkv8kGNPgM51aVGHA733APeu5AyPiXq1hBE2imfLvDRgz5DGykg3QJbaAT2dNQPEUYyjQmbqiDYP29cKWVHEZCDLQhceKE"},
    {1, 1, "Mau2XgZShZuSTGtrhAjCujbbJvsXu6Dp8Ppb7WP81puYfWK3kFNdfs4GJ88wgFqtj9Gz834jhxxQh24eV7AUptVx4hLo98M"},
  };

  // Post-quantum (experimental, testnet only) keys: the 32-byte seed kept in the keys file, and
  // the SHA-256 of the 1280-byte address it gives (owner and recovery digests, ML-KEM-768 key,
  // X25519 key). The first two are the seeds of the two wallets above; the others are fixed
  // patterns (byte i = first + 7 i).
  struct pq_vector
  {
    const char *seed;
    const char *address_sha256;
    const char *x25519_public; // last 32 bytes of the address
  };

  const pq_vector PQ[] = {
    {"1a9756ba62ee2645c1759a8e59ccc4b819abe75b986509ada4d813006acecfcb",
     "d1726136416b3fee4b8ab7e7912551071033e606f345a1ac2d2509c93df2ecdc",
     "601a7ce94392a3ec7cb9568e59ce12aadd3f0f4f0275e79675d9df69d385ac73"},
    {"ee6fb4ab54ac32fe800163b65192d67d236adef5f19a4e361ce0223e71085fcc",
     "628c9fb051d292bcb2844970d00e139008d9ed707e4e016694c662f6cdbfa994", nullptr},
    {"11181f262d343b424950575e656c737a81888f969da4abb2b9c0c7ced5dce3ea",
     "fba3d60697f100d4c941088c37973e0df669313dd2dae1aea48896cb6271f278",
     "5460f48f72d332726a522fb9ca6a41fbdbbefd709231ae505cbb5bcdddba7907"},
    {"5a61686f767d848b9299a0a7aeb5bcc3cad1d8dfe6edf4fb020910171e252c33",
     "81dc573d4e433839004e1ea774a5bd5f5e38c4c04f988eb228e831d0c0802166",
     "fff120cbc902b7a9bcd9fa2bf3093675dfc518803f8a1b5c297104140aba6933"},
  };

  crypto::secret_key secret_from_seed(const char *words)
  {
    crypto::secret_key key;
    std::string language;
    EXPECT_TRUE(crypto::ElectrumWords::words_to_bytes(epee::wipeable_string(words), key, language));
    EXPECT_EQ("English", language);
    return key;
  }

  std::string hex(const crypto::secret_key &key)
  {
    return epee::string_tools::pod_to_hex(unwrap(unwrap(key)));
  }
}

TEST(wallet_key_vectors, ordinary_wallet_from_seed)
{
  const crypto::secret_key spend = secret_from_seed(STD_SEED);
  EXPECT_EQ(STD_SPEND_SECRET, hex(spend));

  tools::wallet2 testnet(cryptonote::TESTNET, 1, true);
  testnet.generate("", "", spend, true, false);
  const cryptonote::account_keys &keys = testnet.get_account().get_keys();
  EXPECT_EQ(STD_SPEND_SECRET, hex(keys.m_spend_secret_key));
  EXPECT_EQ(STD_VIEW_SECRET, hex(keys.m_view_secret_key));
  EXPECT_EQ(STD_SPEND_PUBLIC, epee::string_tools::pod_to_hex(keys.m_account_address.m_spend_public_key));
  EXPECT_EQ(STD_VIEW_PUBLIC, epee::string_tools::pod_to_hex(keys.m_account_address.m_view_public_key));
  for (const subaddress_vector &v : STD_TESTNET)
    EXPECT_EQ(v.address, testnet.get_subaddress_as_str({v.major, v.minor})) << v.major << "," << v.minor;

  testnet.set_seed_language("English");
  epee::wipeable_string words;
  ASSERT_TRUE(testnet.get_seed(words));
  EXPECT_EQ(std::string(STD_SEED), std::string(words.data(), words.size()));

  tools::wallet2 mainnet(cryptonote::MAINNET, 1, true);
  mainnet.generate("", "", spend, true, false);
  EXPECT_EQ(STD_MAINNET_ADDRESS, mainnet.get_address_as_str());
  EXPECT_EQ(STD_VIEW_SECRET, hex(mainnet.get_account().get_keys().m_view_secret_key));
}

TEST(wallet_key_vectors, hash_rooted_account_from_seed)
{
  const crypto::secret_key master = secret_from_seed(HR_SEED);

  const tools::wallet2::hash_rooted_keys derived = tools::wallet2::derive_hash_rooted_keys(master);
  EXPECT_EQ(HR_GENERATE_IMAGE_SECRET, hex(derived.k_generate_image));
  EXPECT_EQ(HR_VIEW_SECRET, hex(derived.k_view));
  EXPECT_EQ(HR_SPEND_PUBLIC, epee::string_tools::pod_to_hex(derived.address.m_spend_public_key));
  EXPECT_EQ(HR_VIEW_PUBLIC, epee::string_tools::pod_to_hex(derived.address.m_view_public_key));

  tools::wallet2 w(cryptonote::TESTNET, 1, true);
  w.generate_hash_rooted("", "", master, true);
  ASSERT_TRUE(w.is_hash_rooted());
  const cryptonote::account_keys &keys = w.get_account().get_keys();
  EXPECT_EQ(HR_GENERATE_IMAGE_SECRET, hex(keys.m_spend_secret_key));
  EXPECT_EQ(HR_VIEW_SECRET, hex(keys.m_view_secret_key));
  for (const subaddress_vector &v : HR_TESTNET)
    EXPECT_EQ(v.address, w.get_subaddress_as_str({v.major, v.minor})) << v.major << "," << v.minor;

  w.set_seed_language("English");
  epee::wipeable_string words;
  ASSERT_TRUE(w.get_seed(words));
  EXPECT_EQ(std::string(HR_SEED), std::string(words.data(), words.size()));
}

TEST(wallet_key_vectors, post_quantum_address_from_seed)
{
  for (const pq_vector &v : PQ)
  {
    std::array<uint8_t, VEY_PQ_SEED_LEN> seed;
    ASSERT_TRUE(epee::string_tools::hex_to_pod(v.seed, seed));
    std::array<uint8_t, VEY_PQ_ADDRESS_LEN> address;
    ASSERT_EQ(VEY_PQ_OK, vey_pq_wallet_address(seed.data(), address.data()));
    crypto::hash digest;
    ASSERT_TRUE(tools::sha256sum(address.data(), address.size(), digest));
    EXPECT_EQ(v.address_sha256, epee::string_tools::pod_to_hex(digest)) << v.seed;
    if (v.x25519_public)
      EXPECT_EQ(v.x25519_public, epee::string_tools::buff_to_hex_nodelimer(
        std::string(reinterpret_cast<const char *>(address.data()) + address.size() - 32, 32))) << v.seed;
  }
}
