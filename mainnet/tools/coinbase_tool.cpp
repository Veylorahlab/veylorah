// Veylorah coinbase inspection / negative-test tool (test networks only).
//
//   veylorah_coinbase_tool devaddr
//   veylorah_coinbase_tool inspect <testnet|mainnet> <block_blob_hex> [fee]
//   veylorah_coinbase_tool txmutate <proof-flip|fee|outpk|keyimage> <tx_hex>
//   veylorah_coinbase_tool samelayout <template_blob_X> <template_blob_Y>
//   veylorah_coinbase_tool link    <testnet|mainnet> <block_blob_hex> <address>
//   veylorah_coinbase_tool tamper  <mode> <testnet|mainnet> <block_blob_hex> <address>
//       modes: none amount destination anchor ephemeral extra-output legacy-amount
//              priv-oldlayout priv-dreuse priv-slot priv-identity priv-fourkeys
//
// "tamper" re-serialises a block template with a modified coinbase so that the
// daemon's consensus rules can be exercised through submit_block. Outputs are
// re-sorted so that only the Veylorah funding rule is under test.
#include <iostream>
#include <stdexcept>
#include <string>
#include <algorithm>
#include "cryptonote_core/cryptonote_tx_utils.h"
#include "cryptonote_core/veylorah_reward_policy.h"
#include "cryptonote_basic/cryptonote_format_utils.h"
#include "cryptonote_basic/cryptonote_basic_impl.h"
#include "carrot_impl/format_utils.h"
#include "carrot_core/payment_proposal.h"
#include "carrot_core/destination.h"
#include "string_tools.h"
#include "ringct/rctOps.h"

using namespace cryptonote;

static network_type parse_net(const std::string& s) {
  if (s == "testnet") return TESTNET;
  if (s == "mainnet") return MAINNET;
  throw std::runtime_error("network must be testnet or mainnet");
}
static block parse_block(const std::string& hex) {
  std::string blob;
  if (!epee::string_tools::parse_hexstr_to_binbuff(hex, blob)) throw std::runtime_error("bad hex");
  block b;
  if (!parse_and_validate_block_from_blob(blob, b)) throw std::runtime_error("bad block blob");
  return b;
}
static account_public_address parse_addr(const std::string& s, network_type net) {
  address_parse_info info;
  if (!get_account_address_from_str(info, net, s)) throw std::runtime_error("bad address");
  return info.address;
}
static uint64_t height_of(const block& b) { return boost::get<txin_gen>(b.miner_tx.vin.at(0)).height; }
static carrot::CarrotCoinbaseEnoteV1 enote_to(const account_public_address& a, uint64_t amount,
    const carrot::janus_anchor_t& anchor, uint64_t height) {
  carrot::CarrotDestinationV1 d;
  carrot::make_carrot_main_address_v1(a.m_spend_public_key, a.m_view_public_key, d);
  carrot::CarrotCoinbaseEnoteV1 e;
  carrot::get_coinbase_enote_v1(carrot::CarrotPaymentProposalV1{d, amount, anchor}, height, e);
  return e;
}
static std::string get_nonce(const transaction& tx) {
  std::vector<tx_extra_field> fields;
  parse_tx_extra(tx.extra, fields);
  tx_extra_nonce n;
  return find_tx_extra_field_by_type(fields, n) ? n.nonce : std::string();
}
static bool same_key(const crypto::public_key& a, const mx25519_pubkey& b) { return 0 == memcmp(&a, &b, 32); }

int main(int argc, char** argv) {
  try {
    if (argc == 2 && std::string(argv[1]) == "devaddr") {
      // Public testnet funding destinations (disposable keys, see veylorah_dev_funding_address).
      for (size_t i = 0; i < 4; ++i)
        std::cout << "fund" << i << " " << get_account_address_as_str(TESTNET, false, veylorah_dev_funding_address(i))
                  << " spendkey " << std::hex << (101 + i * 2) << " viewkey " << (102 + i * 2) << std::dec << std::endl;
      return 0;
    }
    if (argc < 4) throw std::runtime_error("usage: see source header");
    const std::string cmd = argv[1];
    if (cmd == "inspect") {
      const network_type net = parse_net(argv[2]);
      const block b = parse_block(argv[3]);
      const uint64_t fee = argc > 4 ? std::stoull(argv[4]) : 0;
      const uint64_t h = height_of(b);
      uint64_t total = 0; for (const auto& o : b.miner_tx.vout) total += o.amount;
      std::cout << "height " << h << " major_version " << (int)b.major_version
                << " outputs " << b.miner_tx.vout.size() << " total " << total << " fee " << fee << std::endl;
      const auto addl = get_additional_tx_pub_keys_from_extra(b.miner_tx);
      const auto main_pk = get_tx_pub_key_from_extra(b.miner_tx);
      std::cout << "main_tx_pubkey " << (main_pk == crypto::null_pkey ? std::string("none") : epee::string_tools::pod_to_hex(main_pk))
                << " additional_pubkeys " << addl.size() << std::endl;
      const uint64_t subsidy = total - fee;
      const auto split = veylorah::split(subsidy, h);
      std::cout << "expected_split miner " << split.miner << " funds " << split.funds[0] << " " << split.funds[1]
                << " " << split.funds[2] << " " << split.funds[3] << std::endl;
      std::vector<std::string> role(b.miner_tx.vout.size(), "miner?");
      if (b.major_version >= HF_VERSION_CARROT && veylorah::active(h)) {
        const auto exp = veylorah_expected_funding_enotes_v2(h, subsidy, net);
        for (size_t i = 0; i < 4; ++i)
          for (size_t j = 0; j < b.miner_tx.vout.size(); ++j) {
            const auto* c = boost::strict_get<txout_to_carrot_v1>(&b.miner_tx.vout[j].target);
            if (c && c->key == exp[i].onetime_address && b.miner_tx.vout[j].amount == exp[i].amount &&
                c->view_tag == exp[i].view_tag && c->encrypted_janus_anchor == exp[i].anchor_enc &&
                j < addl.size() && same_key(addl[j], exp[i].enote_ephemeral_pubkey))
              role[j] = "fund" + std::to_string(i) + "(K_o,vt,anchor_enc,D_e,amount match)";
          }
      } else if (veylorah::active(h) && b.miner_tx.vout.size() == 5) {
        for (size_t j = 1; j < 5; ++j) role[j] = "fund" + std::to_string(j - 1) + "(legacy position)";
        role[0] = "miner(legacy position 0)";
      }
      for (size_t j = 0; j < b.miner_tx.vout.size(); ++j) {
        crypto::public_key k; get_output_public_key(b.miner_tx.vout[j], k);
        std::cout << "  out[" << j << "] amount " << b.miner_tx.vout[j].amount << " type "
                  << (b.miner_tx.vout[j].target.type() == typeid(txout_to_carrot_v1) ? "carrot_v1" : "tagged_key")
                  << " key " << epee::string_tools::pod_to_hex(k) << " " << role[j] << std::endl;
      }
      size_t mi = 0;
      if (veylorah_miner_output_index(b.miner_tx, b.major_version, net, mi)) std::cout << "miner_output_index " << mi << std::endl;
      const bool ok = validate_veylorah_funding(b.miner_tx, h, subsidy, fee, b.major_version, net);
      std::cout << "validate_veylorah_funding " << (ok ? "PASS" : "FAIL") << std::endl;
      return ok ? 0 : 3;
    }
    if (cmd == "txmutate") {
      // Negative transaction tests: txmutate <proof-flip|fee|outpk|keyimage> <tx_hex>
      const std::string mode = argv[2];
      std::string blob;
      if (!epee::string_tools::parse_hexstr_to_binbuff(std::string(argv[3]), blob)) throw std::runtime_error("bad hex");
      transaction tx;
      if (!parse_and_validate_tx_from_blob(blob, tx)) throw std::runtime_error("bad tx blob");
      std::cerr << "rct type " << (int)tx.rct_signatures.type << " inputs " << tx.vin.size() << " fcmp_pp proof bytes "
                << tx.rct_signatures.p.fcmp_pp.size() << " fee " << tx.rct_signatures.txnFee << std::endl;
      if (mode == "proof-flip") {
        if (tx.rct_signatures.p.fcmp_pp.empty()) throw std::runtime_error("no FCMP++ proof");
        tx.rct_signatures.p.fcmp_pp[tx.rct_signatures.p.fcmp_pp.size() / 2] ^= 0x01;
      } else if (mode == "fee") {
        tx.rct_signatures.txnFee += 1;                       // breaks amount balance
      } else if (mode == "outpk") {
        tx.rct_signatures.outPk.at(0).mask = rct::addKeys(tx.rct_signatures.outPk.at(0).mask, rct::H); // +1 atomic unit
      } else if (mode == "keyimage") {
        boost::get<txin_to_key>(tx.vin.at(0)).k_image = rct::rct2ki(rct::pkGen());
      } else throw std::runtime_error("unknown txmutate mode");
      tx.invalidate_hashes();
      std::cout << epee::string_tools::buff_to_hex_nodelimer(tx_to_blob(tx)) << std::endl;
      return 0;
    }
    if (cmd == "samelayout") {
      // Byte-identity check of two templates for the same height and address that
      // were built by two different implementations. The only per-template inputs
      // are the timestamp, the nonce and (from the miner-privacy height) the random
      // miner key D with the miner output derived from it. Copy those from Y into
      // X, then require the two serialised blocks to be byte-identical.
      block x = parse_block(argv[2]);
      const block y = parse_block(argv[3]);
      // minor_version is the hard-fork vote: each build votes for the highest
      // version it knows (this branch 18, the v0.18 release 16). It is not part
      // of the coinbase and is reported, then normalised.
      std::cout << "header major_version X " << (int)x.major_version << " Y " << (int)y.major_version
                << "; minor_version (fork vote) X " << (int)x.minor_version << " Y " << (int)y.minor_version << std::endl;
      x.timestamp = y.timestamp; x.nonce = y.nonce; x.minor_version = y.minor_version;
      const auto ax = get_additional_tx_pub_keys_from_extra(x.miner_tx);
      const auto ay = get_additional_tx_pub_keys_from_extra(y.miner_tx);
      std::cout << "additional keys: X " << ax.size() << " Y " << ay.size() << std::endl;
      if (!ax.empty() && ax.size() == ay.size()) {
        std::string ex(x.miner_tx.extra.begin(), x.miner_tx.extra.end());
        const std::string dx(reinterpret_cast<const char*>(&ax[0]), 32), dy(reinterpret_cast<const char*>(&ay[0]), 32);
        const size_t pos = ex.find(dx);
        if (pos == std::string::npos || ex.find(dx, pos + 1) != std::string::npos) throw std::runtime_error("D not unique in X extra");
        ex.replace(pos, 32, dy);
        x.miner_tx.extra.assign(ex.begin(), ex.end());
        x.miner_tx.vout.at(0) = y.miner_tx.vout.at(0);
        std::cout << "substituted random miner key D and vout[0] from Y into X" << std::endl;
      }
      x.miner_tx.invalidate_hashes(); x.invalidate_hashes();
      const std::string bx = block_to_blob(x), by = block_to_blob(y);
      size_t first = 0; while (first < std::min(bx.size(), by.size()) && bx[first] == by[first]) ++first;
      const bool same = bx == by;
      std::cout << "coinbase tx (after substituting D/vout[0]) byte-identical: "
                << (t_serializable_object_to_blob(x.miner_tx) == t_serializable_object_to_blob(y.miner_tx) ? "yes" : "NO") << std::endl;
      std::cout << "blob sizes X " << bx.size() << " Y " << by.size() << "; " << (same ? "IDENTICAL" : "DIFFERENT at byte " + std::to_string(first)) << std::endl;
      std::cout << "coinbase extra (Y): " << epee::string_tools::buff_to_hex_nodelimer(std::string(y.miner_tx.extra.begin(), y.miner_tx.extra.end())) << std::endl;
      return same ? 0 : 4;
    }
    if (cmd == "link") {
      // Can the miner's address be tested against the coinbase using public data only?
      const network_type net = parse_net(argv[2]);
      const block b = parse_block(argv[3]);
      const account_public_address a = parse_addr(argv[4], net);
      const uint64_t h = height_of(b);
      if (b.major_version < HF_VERSION_CARROT) {
        const std::string domain = (net == MAINNET ? std::string("Veylorah/mainnet/funding-v1/") : std::string("Veylorah/devnet/funding-v1/")) + std::to_string(h);
        if (net == MAINNET) throw std::runtime_error("mainnet legacy domain needs manifest digest; use testnet");
        crypto::secret_key sec; crypto::hash_to_scalar(domain.data(), domain.size(), sec);
        crypto::key_derivation d; crypto::public_key k;
        crypto::generate_key_derivation(a.m_view_public_key, sec, d);
        crypto::derive_public_key(d, 0, a.m_spend_public_key, k);
        crypto::public_key actual; get_output_public_key(b.miner_tx.vout.at(0), actual);
        std::cout << "legacy: K_o derived from PUBLIC funding-v1 tx key for candidate address = " << epee::string_tools::pod_to_hex(k)
                  << (k == actual ? "  -> MATCHES vout[0]: miner address LINKABLE" : "  -> no match") << std::endl;
        return k == actual ? 10 : 11;
      }
      // Carrot: the only public anchors are the funding anchors. Try them (and the
      // all-ones anchor) for the candidate address against every output.
      std::vector<carrot::janus_anchor_t> anchors;
      for (size_t i = 0; i < 4; ++i) anchors.push_back(veylorah_funding_anchor_v2(h, i, net));
      bool any = false;
      for (const auto& an : anchors)
        for (const auto& o : b.miner_tx.vout) {
          const auto e = enote_to(a, o.amount, an, h);
          crypto::public_key k; get_output_public_key(o, k);
          if (k == e.onetime_address) any = true;
        }
      std::cout << "carrot: candidate address tested against all outputs with all public anchors: "
                << (any ? "MATCH (linkable)" : "no match (not linkable from public data)") << std::endl;
      return any ? 10 : 11;
    }
    if (cmd == "tamper") {
      if (argc < 6) throw std::runtime_error("tamper <mode> <net> <blob> <address>");
      const std::string mode = argv[2];
      const network_type net = parse_net(argv[3]);
      block b = parse_block(argv[4]);
      const account_public_address attacker = parse_addr(argv[5], net);
      const uint64_t h = height_of(b);
      transaction& tx = b.miner_tx;
      if (mode == "legacy-amount") {
        if (tx.vout.size() != 5) throw std::runtime_error("not a legacy funded coinbase");
        tx.vout[1].amount -= 1; tx.vout[0].amount += 1;
      } else if (mode.rfind("priv-", 0) == 0) {
        // Miner-privacy range (v16, from H): tamper with the [D,R,R,R,R] layout.
        if (net != TESTNET) throw std::runtime_error("priv-* modes use the public testnet funding domain");
        const std::string domain = std::string("Veylorah/devnet/funding-v1/") + std::to_string(h);
        crypto::secret_key r; crypto::hash_to_scalar(domain.data(), domain.size(), r);
        crypto::public_key R; crypto::secret_key_to_public_key(r, R);
        auto add = get_additional_tx_pub_keys_from_extra(tx);
        if (mode == "priv-early") {                // new layout BEFORE H (must be rejected)
          if (!add.empty()) throw std::runtime_error("already has additional keys");
          const keypair d = keypair::generate(hw::get_device("default"));
          crypto::key_derivation dd; crypto::public_key k; crypto::view_tag vt;
          crypto::generate_key_derivation(attacker.m_view_public_key, d.sec, dd);
          crypto::derive_public_key(dd, 0, attacker.m_spend_public_key, k);
          crypto::derive_view_tag(dd, 0, vt);
          set_tx_out(tx.vout[0].amount, k, true, vt, tx.vout[0]);
          std::vector<crypto::public_key> v(5, R); v[0] = d.pub;
          add_additional_tx_pub_keys_to_extra(tx.extra, v);
          tx.invalidate_hashes(); b.invalidate_hashes();
          std::cout << epee::string_tools::buff_to_hex_nodelimer(block_to_blob(b)) << std::endl;
          return 0;
        }
        if (add.size() != 5) throw std::runtime_error("not a miner-privacy coinbase");
        const auto miner_from = [&](const crypto::secret_key& sec) {
          crypto::key_derivation d; crypto::public_key k; crypto::view_tag vt;
          crypto::generate_key_derivation(attacker.m_view_public_key, sec, d);
          crypto::derive_public_key(d, 0, attacker.m_spend_public_key, k);
          crypto::derive_view_tag(d, 0, vt);
          tx_out o; set_tx_out(tx.vout[0].amount, k, true, vt, o); return o;
        };
        remove_field_from_tx_extra(tx.extra, typeid(tx_extra_additional_pub_keys));
        if (mode == "priv-oldlayout") {            // pre-H layout at/after H: miner on the public key
          tx.vout[0] = miner_from(r);
        } else if (mode == "priv-dreuse") {        // D = R
          add[0] = R; tx.vout[0] = miner_from(r);
          add_additional_tx_pub_keys_to_extra(tx.extra, add);
        } else if (mode == "priv-slot") {          // a funding slot != R
          add[2] = keypair::generate(hw::get_device("default")).pub;
          add_additional_tx_pub_keys_to_extra(tx.extra, add);
        } else if (mode == "priv-identity") {      // D = identity point (8*D == identity)
          crypto::public_key id{}; id.data[0] = 1; add[0] = id;
          add_additional_tx_pub_keys_to_extra(tx.extra, add);
        } else if (mode == "priv-fourkeys") {      // 4 additional keys
          add.pop_back();
          add_additional_tx_pub_keys_to_extra(tx.extra, add);
        } else throw std::runtime_error("unknown priv mode");
      } else {
        std::vector<carrot::CarrotCoinbaseEnoteV1> enotes;
        if (!carrot::try_load_carrot_from_coinbase_transaction_v1(tx, enotes)) throw std::runtime_error("not a carrot coinbase");
        uint64_t total = 0; for (const auto& e : enotes) total += e.amount;
        size_t mi = 0;
        if (!veylorah_miner_output_index(tx, b.major_version, net, mi)) throw std::runtime_error("cannot find miner output");
        size_t f0 = (mi == 0) ? 1 : 0; // some funding output
        const uint64_t fund_amount = enotes[f0].amount;
        const auto exp_anchor = [&](size_t idx) {
          // identify which fund this enote is by D_e
          for (size_t i = 0; i < 4; ++i) {
            const auto e = enote_to(veylorah_funding_address(i, net), fund_amount, veylorah_funding_anchor_v2(h, i, net), h);
            if (0 == memcmp(&e.enote_ephemeral_pubkey, &enotes[idx].enote_ephemeral_pubkey, 32)) return i;
          }
          throw std::runtime_error("fund not identified");
        };
        const size_t fi = exp_anchor(f0);
        const auto fund_addr = veylorah_funding_address(fi, net);
        if (mode == "none") {
        } else if (mode == "amount") {
          enotes[f0] = enote_to(fund_addr, fund_amount - 1, veylorah_funding_anchor_v2(h, fi, net), h);
          enotes[mi] = enote_to(attacker, enotes[mi].amount + 1, carrot::gen_janus_anchor(), h);
        } else if (mode == "destination") {
          enotes[f0] = enote_to(attacker, fund_amount, veylorah_funding_anchor_v2(h, fi, net), h);
        } else if (mode == "anchor") {
          enotes[f0] = enote_to(fund_addr, fund_amount, carrot::gen_janus_anchor(), h);
        } else if (mode == "ephemeral") {
          const auto other = enote_to(fund_addr, fund_amount, carrot::gen_janus_anchor(), h);
          enotes[f0].enote_ephemeral_pubkey = other.enote_ephemeral_pubkey; // K_o, vt, anchor_enc unchanged
        } else if (mode == "extra-output") {
          enotes[mi] = enote_to(attacker, enotes[mi].amount - 1, carrot::gen_janus_anchor(), h);
          enotes.push_back(enote_to(attacker, 1, carrot::gen_janus_anchor(), h));
        } else throw std::runtime_error("unknown mode");
        std::sort(enotes.begin(), enotes.end(), [](const carrot::CarrotCoinbaseEnoteV1& x, const carrot::CarrotCoinbaseEnoteV1& y)
          { return x.onetime_address < y.onetime_address; });
        uint64_t total2 = 0; for (const auto& e : enotes) total2 += e.amount;
        if (total2 != total) throw std::runtime_error("internal: total changed");
        const std::string nonce = get_nonce(tx);
        tx = carrot::store_carrot_to_coinbase_transaction_v1(enotes, nonce);
      }
      tx.invalidate_hashes();
      b.invalidate_hashes();
      std::cout << epee::string_tools::buff_to_hex_nodelimer(block_to_blob(b)) << std::endl;
      return 0;
    }
    throw std::runtime_error("unknown command");
  } catch (const std::exception& e) { std::cerr << "error: " << e.what() << std::endl; return 1; }
}
