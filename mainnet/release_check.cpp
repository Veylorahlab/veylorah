#include <iostream>
#include <stdexcept>
#include <limits>
#include <algorithm>
#include <string>
#include "veylorah_mainnet_config.h"
#include "cryptonote_core/cryptonote_tx_utils.h"
#include "cryptonote_core/veylorah_reward_policy.h"
#include "cryptonote_core/veylorah_miner_privacy.h"
#include "veylorah_upgrade_heights.h"
#include "pq/pq_config.h"
#include "cryptonote_basic/account.h"
#include "cryptonote_basic/cryptonote_format_utils.h"
#include "cryptonote_config.h"
#include "string_tools.h"
using namespace cryptonote;
static void require(bool b,const char* message){if(!b)throw std::runtime_error(message);}
int main(int argc,char** argv){
 try {
  const bool production = argc > 1 && std::string(argv[1]) == "--production";
  const bool qa = argc > 1 && std::string(argv[1]) == "--qa";
  require((production && argc == 11) || (qa && argc == 3),
    "Usage: --production GENESIS MANIFEST_HASH NETWORK_ID ADDRESS1 ADDRESS2 ADDRESS3 ADDRESS4 SEED1 SEED2; or --qa GENESIS");
  require(veylorah_mainnet::configured, "unconfigured build cannot pass release verification");
  if (production) {
    require(!veylorah_mainnet::validation_only, "validation-only build cannot pass production verification");
    require(std::string(argv[3]) == veylorah_mainnet::manifest_sha256, "manifest digest mismatch");
    static const char hex[] = "0123456789abcdef";
    std::string network;
    for (auto b: config::NETWORK_ID) { network += hex[b >> 4]; network += hex[b & 15]; }
    require(network == argv[4], "network identifier mismatch");
    for (unsigned i=0; i<4; ++i)
      require(std::string(argv[5+i]) == veylorah_mainnet::funding_addresses[i], "funding address mismatch");
    for (unsigned i=0; i<2; ++i)
      require(std::string(argv[9+i]) == veylorah_mainnet::seeds[i], "seed endpoint mismatch");
  } else require(veylorah_mainnet::validation_only, "QA mode requires a validation-only build");
  require(veylorah::funding_start == 16 && veylorah::funding_blocks == 1576800 &&
    veylorah::weights == std::array<uint64_t,4>{{572,165,119,144}}, "compiled monetary policy mismatch");
  require(config::CRYPTONOTE_PUBLIC_ADDRESS_BASE58_PREFIX == 124 &&
    config::CRYPTONOTE_PUBLIC_INTEGRATED_ADDRESS_BASE58_PREFIX == 125 &&
    config::CRYPTONOTE_PUBLIC_SUBADDRESS_BASE58_PREFIX == 126 &&
    config::P2P_DEFAULT_PORT == 58080 && config::RPC_DEFAULT_PORT == 58081 &&
    config::ZMQ_RPC_DEFAULT_PORT == 58082, "compiled network prefixes or ports mismatch");
  block genesis;
  require(generate_genesis_block(genesis,config::GENESIS_TX,config::GENESIS_NONCE),"genesis creation failed");
  const auto hash=epee::string_tools::pod_to_hex(get_block_hash(genesis));
  std::cout<<"Genesis: "<<hash<<std::endl;
  require(hash==argv[2],"genesis does not match frozen manifest");
  require(genesis.miner_tx.vout.empty(), "genesis must contain zero outputs");
  require(genesis.miner_tx.vin.size() == 1 &&
    genesis.miner_tx.vin[0].type() == typeid(txin_gen) &&
    boost::get<txin_gen>(genesis.miner_tx.vin[0]).height == 0,
    "invalid genesis generation input");
  std::cout << "Genesis allocation: 0 atomic units, 0 outputs" << std::endl;
  account_base account;account.generate();const auto address=account.get_keys().m_account_address;
  transaction tx;
  if(!veylorah_mainnet_ready()){
   require(!construct_miner_tx(16,300000,0,0,0,address,tx,{},1,16,MAINNET),"unconfigured mainnet created a funded block");
   std::cout<<"PASS: unconfigured mainnet refuses funding construction"<<std::endl;
   return 2;
  }
  for(uint64_t h: {uint64_t(16),uint64_t(17),veylorah::funding_end-1,veylorah::funding_end}){
   const uint64_t fees=1234567;
   require(construct_miner_tx(h,300000,0,0,fees,address,tx,{},1,16,MAINNET),"mainnet miner tx failed");
   uint64_t total=0;for(const auto& o:tx.vout)total+=o.amount;
   require(total>=fees,"subsidy underflow");
   require(validate_veylorah_funding(tx,h,total-fees,fees,16,MAINNET),"mainnet allocation rejected");
   if(veylorah::active(h)){
    require(tx.vout.size()==5,"wrong output count");
    auto bad=tx;bad.vout[1].amount++;bad.vout[0].amount--;
    require(!validate_veylorah_funding(bad,h,total-fees,fees,16,MAINNET),"redirected subsidy accepted");
    transaction test;
    require(construct_miner_tx(h,300000,0,0,fees,address,test,{},1,16,TESTNET),"test fixture construction failed");
    require(!validate_veylorah_funding(test,h,total-fees,fees,16,MAINNET),"testnet coinbase accepted on mainnet");
   } else require(tx.vout.size()==1,"funding outputs remained after cutoff");
  }
  {
   // Miner-privacy upgrade (v16 range): identical rule to the v0.18-based release.
   const uint64_t H = veylorah::miner_privacy_mainnet_height;
   std::cout << "Miner privacy activation height (mainnet): " << H << std::endl;
   std::cout << "Miner privacy activation height (testnet): " << veylorah::miner_privacy_testnet_height
             << (veylorah::miner_privacy_testnet_height_overridden ? "  ** QA OVERRIDE: NOT A RELEASE BUILD, DO NOT PUBLISH **" : "")
             << std::endl;
   std::cout << "FCMP++ v17/v18 heights (mainnet): " << veylorah_upgrade::mainnet_v17_height << " / " << veylorah_upgrade::mainnet_v18_height
             << (veylorah_upgrade::mainnet_activation_set ? "" : "  (PLACEHOLDER, not activated)") << std::endl;
   std::cout << "FCMP++ v17/v18 heights (testnet): " << veylorah_upgrade::testnet_v17_height << " / " << veylorah_upgrade::testnet_v18_height
             << (veylorah_upgrade::testnet_fork_heights_overridden ? "  ** QA OVERRIDE: NOT A RELEASE BUILD, DO NOT PUBLISH **" : "") << std::endl;
   std::cout << "Post-quantum payments (experimental) v19 height (mainnet): " << pq::MAINNET_PQ_ACTIVATION_HEIGHT
             << ", network tag " << pq::network_tag(pq::network::MAINNET) << std::endl;
   require(!(production && veylorah::miner_privacy_testnet_height_overridden),
     "testnet miner-privacy height overridden (QA build) cannot pass production verification");
   require(!(production && veylorah_upgrade::testnet_fork_heights_overridden),
     "testnet fork heights overridden (QA build) cannot pass production verification");
   for(uint64_t h: {H-1, H}){
    const uint64_t fees=1234567;
    require(construct_miner_tx(h,300000,0,0,fees,address,tx,{},1,16,MAINNET),"mainnet miner tx failed at privacy boundary");
    uint64_t total=0;for(const auto& o:tx.vout)total+=o.amount;
    require(validate_veylorah_funding(tx,h,total-fees,fees,16,MAINNET),"mainnet allocation rejected at privacy boundary");
    const auto additional=get_additional_tx_pub_keys_from_extra(tx);
    const auto main_key=get_tx_pub_key_from_extra(tx);
    if(veylorah::miner_privacy_active(h,MAINNET)){
     require(additional.size()==5 && additional[0]!=main_key,"miner output key not private after activation");
     for(size_t i=1;i<5;++i) require(additional[i]==main_key,"funding slots must repeat the deterministic key");
    } else require(additional.empty(),"additional keys present before activation");
   }
  }
  std::cout << (production ? "PASS: PRODUCTION identity and funding verification" : "PASS: QA ONLY identity and funding verification; not production approval") << std::endl;
  return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
}
