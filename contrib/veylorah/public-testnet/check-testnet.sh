#!/usr/bin/env bash
# Read-only status of the PUBLIC FCMP++ TESTNET node. Changes nothing.
#   bash check-testnet.sh        (sudo optional; needed only to read the log file)
set -uo pipefail
RPC=http://127.0.0.1:48081; SVC=veylorah-testnet
PASS=0; FAIL=0
ok()  { PASS=$((PASS+1)); echo "[ OK ] $*"; }
bad() { FAIL=$((FAIL+1)); echo "[FAIL] $*"; }
systemctl is-active --quiet $SVC && ok "$SVC active (MainPID $(systemctl show -p MainPID --value $SVC))" || bad "$SVC not active"
systemctl show -p CPUQuotaPerSecUSec -p MemoryMax --value $SVC 2>/dev/null | paste -sd' ' | sed 's/^/       limits: CPUQuota per sec, MemoryMax = /'
INFO=$(curl -s --max-time 5 $RPC/get_info || true)
if echo "$INFO" | grep -q '"nettype": "testnet"'; then
  g() { echo "$INFO" | python3 -c "import sys,json;print(json.load(sys.stdin)['$1'])"; }
  ok "node: height $(g height) target $(g target_height) synchronized $(g synchronized) peers out/in $(g outgoing_connections_count)/$(g incoming_connections_count) version $(g version)"
  HF=$(curl -s --max-time 5 $RPC/json_rpc -d '{"jsonrpc":"2.0","id":"0","method":"hard_fork_info"}' | python3 -c 'import sys,json;r=json.load(sys.stdin)["result"];print(r["version"])')
  echo "       hard fork version $HF  (schedule: privacy H=60, v17=120 FCMP++/Carrot, v18=140 FCMP++ only)"
  echo "       top block $(g top_block_hash)"
  # A transaction that sits in the pool for a long time is the sign of a relay problem
  # (for example --onion without a Tor peer): it is never mined.
  OLD=$(curl -s --max-time 5 $RPC/get_transaction_pool | python3 -c '
import sys, json, time
txs = json.load(sys.stdin).get("transactions") or []
print(sum(1 for t in txs if time.time() - t.get("receive_time", time.time()) > 1800))' 2>/dev/null || echo "?")
  [ "$OLD" = 0 ] && ok "no transaction waiting in the pool for more than 30 minutes" || bad "$OLD transaction(s) waiting in the pool for more than 30 minutes (relay problem; see README 'Using Tor')"
else bad "no testnet RPC answer on 127.0.0.1:48081"; fi
ss -Hltn | awk '{print $4}' | grep -q ':48080$' && ok "P2P listening on 48080" || bad "P2P 48080 not listening"
ss -Hltn | awk '{print $4}' | grep -E ':48081$' | grep -qv '^127.0.0.1:' && bad "RPC 48081 exposed beyond 127.0.0.1" || ok "RPC 48081 loopback only"
systemctl is-active --quiet veylorah-node.service && ok "mainnet veylorah-node.service still active (not managed by this package)" || echo "[INFO] veylorah-node.service not active (not managed by this package)"
if [ -r /var/lib/veylorah-testnet/node ]; then du -sh /var/lib/veylorah-testnet 2>/dev/null | sed 's/^/       testnet data: /'; else echo "       testnet data: (run with sudo to see the size)"; fi
[ -r /var/lib/veylorah-testnet/node/veylorahd.log ] && { echo "       last log lines:"; tail -n 5 /var/lib/veylorah-testnet/node/veylorahd.log | cut -c1-160 | sed 's/^/         /'; }
echo "RESULT: $([ $FAIL = 0 ] && echo PASS || echo FAIL) ($PASS ok, $FAIL failed)"
[ $FAIL = 0 ]
