#include "daemon/validation_isolation.h"
#include <iostream>
#include <stdexcept>
using boost::program_options::variables_map;
using boost::program_options::variable_value;
template<class T> void set(variables_map& v, const char* key, T value) { v.erase(key); v.insert({key, variable_value(value, false)}); }
void require(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
int main() {
 variables_map base;
 set(base,"p2p-bind-ip",std::string("127.0.0.1"));set(base,"rpc-bind-ip",std::string("127.0.0.1"));set(base,"no-zmq",true);
 set(base,"add-exclusive-node",std::vector<std::string>{"127.0.0.1:58080"});
 require(veylorah_validation::isolation_error(base).empty(),"baseline rejected");
 unsigned cases=1;
 const auto reject=[&](variables_map v) { require(!veylorah_validation::isolation_error(v).empty(),"unsafe settings accepted");++cases; };
 for(const char* k:{"p2p-bind-ip","rpc-bind-ip"}){auto v=base;set(v,k,std::string("0.0.0.0"));reject(v);}
 for(const char* k:{"p2p-use-ipv6","rpc-use-ipv6"}){auto v=base;set(v,k,true);set(v,"p2p-bind-ipv6-address",std::string("::"));set(v,"rpc-bind-ipv6-address",std::string("::"));reject(v);}
 {auto v=base;set(v,"rpc-restricted-bind-port",std::string("58089"));set(v,"rpc-restricted-bind-ip",std::string("0.0.0.0"));reject(v);}
 {auto v=base;set(v,"rpc-restricted-bind-port",std::string("58089"));set(v,"rpc-restricted-bind-ip",std::string("127.0.0.1"));set(v,"rpc-use-ipv6",true);set(v,"rpc-bind-ipv6-address",std::string("::1"));set(v,"rpc-restricted-bind-ipv6-address",std::string("::"));reject(v);}
 {auto v=base;set(v,"no-zmq",false);reject(v);}
 for(const char* k:{"zmq-pub","tx-proxy","anonymous-inbound"}){auto v=base;set(v,k,std::vector<std::string>{"tcp://0.0.0.0:5555"});reject(v);}
 for(const char* k:{"proxy","bootstrap-daemon-address","bootstrap-daemon-proxy"}){auto v=base;set(v,k,std::string("192.0.2.1:80"));reject(v);}
 {auto v=base;set(v,"enable-dns-blocklist",true);reject(v);}
 {auto v=base;set(v,"igd",std::string("enabled"));reject(v);}
 for(const char* k:{"seed-node","add-peer","add-priority-node","add-exclusive-node"})
  for(const char* addr:{"192.0.2.1:58080","localhost:58080","127.0.0.1.evil:58080","[::]:58080","127.0.0.1:65536","127.0.0.1:0"}){auto v=base;set(v,k,std::vector<std::string>{addr});reject(v);}
 {auto v=base;v.erase("add-exclusive-node");reject(v);set(v,"offline",true);require(veylorah_validation::isolation_error(v).empty(),"offline rejected");++cases;}
 {auto v=base;set(v,"p2p-use-ipv6",true);set(v,"p2p-bind-ipv6-address",std::string("::1"));set(v,"rpc-use-ipv6",true);set(v,"rpc-bind-ipv6-address",std::string("::1"));set(v,"add-exclusive-node",std::vector<std::string>{"[::1]:58080"});require(veylorah_validation::isolation_error(v).empty(),"IPv6 loopback rejected");++cases;}
 std::cout<<"PASS "<<cases<<" isolation configurations\n";
}
