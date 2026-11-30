#pragma once
#include <cstddef>
#include <boost/program_options/variables_map.hpp>
#include <string>
#include <vector>

namespace veylorah_validation {
// Numeric literals only: no DNS rebinding or proxy interpretation in QA peers.
inline bool loopback_endpoint(const std::string& value) {
  std::size_t offset;
  if (value.compare(0, 10, "127.0.0.1:") == 0) offset = 10;
  else if (value.compare(0, 6, "[::1]:") == 0) offset = 6;
  else return false;
  if (value.size() <= offset || value.size() - offset > 5) return false;
  unsigned port = 0;
  for (std::size_t i = offset; i < value.size(); ++i) {
    if (value[i] < '0' || value[i] > '9') return false;
    port = port * 10 + value[i] - '0';
  }
  return port > 0 && port <= 65535;
}
inline std::string isolation_error(const boost::program_options::variables_map& vm) {
  const auto text = [&](const char* k) { auto i=vm.find(k); return i==vm.end() || i->second.empty() ? std::string{} : i->second.as<std::string>(); };
  const auto flag = [&](const char* k) { auto i=vm.find(k); return i!=vm.end() && !i->second.empty() && i->second.as<bool>(); };
  const auto list = [&](const char* k) { auto i=vm.find(k); return i==vm.end() || i->second.empty() ? std::vector<std::string>{} : i->second.as<std::vector<std::string>>(); };
  if (text("p2p-bind-ip") != "127.0.0.1" || text("rpc-bind-ip") != "127.0.0.1") return "IPv4 P2P/RPC binds must be 127.0.0.1";
  if (flag("p2p-use-ipv6") && text("p2p-bind-ipv6-address") != "::1") return "IPv6 P2P bind must be ::1";
  if (flag("rpc-use-ipv6") && text("rpc-bind-ipv6-address") != "::1") return "IPv6 RPC bind must be ::1";
  if (!text("rpc-restricted-bind-port").empty()) {
    if (text("rpc-restricted-bind-ip") != "127.0.0.1") return "restricted IPv4 RPC bind must be 127.0.0.1";
    if (flag("rpc-use-ipv6") && text("rpc-restricted-bind-ipv6-address") != "::1") return "restricted IPv6 RPC bind must be ::1";
  }
  if (!flag("no-zmq") || !list("zmq-pub").empty()) return "ZMQ must be disabled with --no-zmq and no publish endpoints";
  if (!text("proxy").empty() || !text("bootstrap-daemon-address").empty() || !text("bootstrap-daemon-proxy").empty() || !list("tx-proxy").empty() || !list("anonymous-inbound").empty()) return "proxies, anonymous listeners and bootstrap daemons are disabled";
  if (flag("enable-dns-blocklist")) return "DNS blocklist lookups are disabled";
  if (!text("igd").empty() && text("igd") != "disabled") return "UPnP must be disabled";
  for (const auto* name : {"add-peer", "add-priority-node", "seed-node", "add-exclusive-node"})
    for (const auto& peer : list(name)) if (!loopback_endpoint(peer)) return std::string(name) + " requires numeric loopback host:port";
  if (!flag("offline") && list("add-exclusive-node").empty()) return "online validation requires explicit loopback --add-exclusive-node peers";
  return {};
}
}
