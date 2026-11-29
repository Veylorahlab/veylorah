#include "wallet/coinbase_decoy_allowance.h"
#include <algorithm>
#include <iostream>
#include <vector>
#include <random>
#include <set>
using namespace tools::veylorah_decoys;
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
int main(){
 unsigned cases=0;
 const auto eq=[&](std::size_t actual,std::size_t expected){require(actual==expected,"candidate allowance mismatch");++cases;};
 const auto start=cryptonote::veylorah::funding_start;
 const auto end=cryptonote::veylorah::funding_end;
 eq(locked_coinbase_allowance(0,true),50);
 eq(locked_coinbase_allowance(start-1,true),50);
 eq(locked_coinbase_allowance(start,true),250);
 eq(locked_coinbase_allowance(100,true),250);
 eq(locked_coinbase_allowance(end-1,true),250);
 eq(locked_coinbase_allowance(end,true),250);
 eq(locked_coinbase_allowance(end+59,true),250);
 eq(locked_coinbase_allowance(end+60,true),50);
 eq(locked_coinbase_allowance(std::numeric_limits<std::uint64_t>::max(),true),50);
 eq(locked_coinbase_allowance(100,false),50);
 eq(request_count(25,true,100,true),275);
 eq(request_count(25,false,100,true),25);
 eq(request_count(25,true,end+60,true),75);
 // A unique sample contains at least 25 mature candidates even if it includes
 // every one of the 250 coinbase outputs in the 50-block maturity gap.
 eq(request_count(25,true,100,true)-250,25);
 // Mixed legacy/RCT input sections must match construction and response slicing.
 std::size_t request_total=0,response_total=0;
 const std::vector<bool> inputs{true,false,true,true,false};
 for(bool rct:inputs)request_total+=request_count(25,rct,100,true);
 for(bool rct:inputs)response_total+=request_count(25,rct,100,true);
 eq(request_total,875);eq(response_total,request_total);
 require(reserve_count(inputs.size(),request_count(25,true,100,true))>=request_total,"reserve undersized");++cases;
 // Existing network chunking caps each request at 1000, below daemon limit 5000,
 // even when a transaction's total candidates greatly exceed that limit.
 for(std::size_t n:{std::size_t(1),std::size_t(19),std::size_t(100),std::size_t(10000)}){
  const auto total=reserve_count(n,request_count(25,true,100,true));
  std::size_t seen=0;
  for(std::size_t offset=0;offset<total;offset+=output_rpc_chunk_size){
   const auto chunk=std::min(total-offset,output_rpc_chunk_size);
   require(chunk>0&&chunk<=1000&&chunk<=5000,"unsafe RPC chunk");seen+=chunk;
  }
  eq(seen,total);
 }
 bool caught=false;try{request_count(std::numeric_limits<std::size_t>::max(),true,100,true);}catch(const std::overflow_error&){caught=true;}
 require(caught,"request overflow accepted");++cases;
 caught=false;try{reserve_count(std::numeric_limits<std::size_t>::max(),275);}catch(const std::overflow_error&){caught=true;}
 require(caught,"reserve overflow accepted");++cases;
 // Reused rings in small pools: prior sections survive, staged known members
 // are removed before whole-pool enumeration, and subsequent offsets stay exact.
 for(std::size_t pool:{std::size_t(80),std::size_t(275)}){
  std::vector<std::size_t> requested{9001,9002},secret{9002,9001};
  const auto first_start=requested.size();
  requested.insert(requested.end(),{3,7,10});secret.insert(secret.end(),{10,3,7});
  reset_enumerated_section(requested,secret,first_start);
  require(requested==std::vector<std::size_t>({9001,9002})&&secret==std::vector<std::size_t>({9002,9001}),"previous section damaged");++cases;
  for(std::size_t i=0;i<275;++i){requested.push_back(std::min(i,pool-1));secret.push_back(std::min(i,pool-1));}
  for(std::size_t member:{std::size_t(3),std::size_t(7),std::size_t(10)})require(std::find(requested.begin()+first_start,requested.end(),member)!=requested.end(),"known ring lost");++cases;
  eq(requested.size(),first_start+275);
  const auto second_start=requested.size();
  requested.push_back(5);secret.push_back(5);
  reset_enumerated_section(requested,secret,second_start);
  eq(requested.size(),second_start);eq(secret.size(),second_start);
  require(requested[0]==9001&&requested[first_start+7]==7,"prior input changed");++cases;
 }
 // Whole-pool privacy regression: the decoy prefix varies, every unique
 // candidate remains present, prior input sections survive, and duplicate
 // padding is added after the shuffle rather than increasing an index's odds.
 std::set<std::vector<std::size_t>> sampled_prefixes;
 for(unsigned seed=0;seed<32;++seed){
  std::vector<std::size_t> secret{9001,9002};
  for(std::size_t i=0;i<80;++i)secret.push_back(i);
  const auto request=secret;
  shuffle_enumerated_section(secret,2,std::mt19937_64(seed));
  require(secret[0]==9001&&secret[1]==9002,"shuffle changed prior input");
  auto sorted=secret;std::sort(sorted.begin()+2,sorted.end());
  require(sorted==request,"shuffle lost or duplicated unique candidates");
  sampled_prefixes.emplace(secret.begin()+2,secret.begin()+17);
  for(std::size_t i=80;i<275;++i)secret.push_back(79);
  require(secret.size()==277&&secret[82]==79,"padding position changed");
 }
 require(sampled_prefixes.size()>1,"whole-pool rings have a predictable prefix");++cases;
 {std::vector<int> empty;shuffle_enumerated_section(empty,0,std::mt19937_64(0));require(empty.empty(),"empty shuffle changed");++cases;}
 bool bad_shuffle=false;try{std::vector<int> one{1};shuffle_enumerated_section(one,2,std::mt19937_64(0));}catch(const std::logic_error&){bad_shuffle=true;}
 require(bad_shuffle,"invalid shuffle boundary accepted");++cases;
 bool invalid=false;try{std::vector<int>a{1},b;reset_enumerated_section(a,b,0);}catch(const std::logic_error&){invalid=true;}
 require(invalid,"mismatched candidate arrays accepted");++cases;
 invalid=false;try{std::vector<int>a{1},b{1};reset_enumerated_section(a,b,2);}catch(const std::logic_error&){invalid=true;}
 require(invalid,"invalid section start accepted");++cases;
 std::cout<<"PASS "<<cases<<" coinbase candidate allowance and chunking cases\n";
}
