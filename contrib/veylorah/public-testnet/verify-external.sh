#!/usr/bin/env bash
# Run on ANY machine other than the seed VPS to show that a fresh external node
# syncs the public FCMP++ testnet and completes a transfer.
#   ./verify-external.sh [seed_host:port]       (default 85.190.118.82:48080)
# Needs: this package directory, ~2 GB RAM, outbound TCP to the seed.
# Uses a temporary data dir and loopback-only RPC; leaves nothing running on exit.
set -euo pipefail
SEED="${1:-85.190.118.82:48080}"; D="$(cd "$(dirname "$0")" && pwd)"
W=$(mktemp -d /tmp/veylorah-fcmp-verify.XXXXXX); RPC=48781; WRPC=48791
cleanup() { curl -s -X POST http://127.0.0.1:$RPC/stop_daemon -d '{}' >/dev/null 2>&1 || true; kill "${WPID:-0}" 2>/dev/null || true; }
trap cleanup EXIT
j() { curl -s http://127.0.0.1:$1/json_rpc -d "{\"jsonrpc\":\"2.0\",\"id\":\"0\",\"method\":\"$2\",\"params\":${3:-{\}}}"; }
echo "== 1. checksums"; (cd "$D" && sha256sum -c --quiet SHA256SUMS) && echo OK
echo "== 2. fresh node, peer $SEED only"
"$D/bin/veylorahd" --testnet --data-dir "$W/node" --p2p-bind-ip 127.0.0.1 --p2p-bind-port 48780 \
  --rpc-bind-ip 127.0.0.1 --rpc-bind-port $RPC --no-zmq --no-igd --add-exclusive-node "$SEED" \
  --log-file "$W/node.log" --non-interactive --detach --pidfile "$W/node.pid"
sleep 20; T0=$(date +%s)
while :; do
  I=$(curl -s http://127.0.0.1:$RPC/get_info || true)
  H=$(echo "$I" | python3 -c 'import sys,json;d=json.load(sys.stdin);print(d["height"],d["target_height"],d["synchronized"],d["outgoing_connections_count"])' 2>/dev/null || echo "0 0 False 0")
  set -- $H; echo "   height $1 target $2 synchronized $3 peers $4"
  if [ "$3" = True ] && [ "$1" -ge "$2" ] && [ "$4" -ge 1 ]; then break; fi
  sleep 15
done
echo "   synced to height $1 in $(( $(date +%s) - T0 ))s; top hash $(echo "$I" | python3 -c 'import sys,json;print(json.load(sys.stdin)["top_block_hash"])')"
j $RPC hard_fork_info | python3 -c 'import sys,json;r=json.load(sys.stdin)["result"];print("   hard fork version",r["version"])'
echo "== 3. two wallets"
"$D/bin/veylorah-wallet-rpc" --testnet --daemon-address 127.0.0.1:$RPC --trusted-daemon --rpc-bind-ip 127.0.0.1 \
  --rpc-bind-port $WRPC --disable-rpc-login --wallet-dir "$W" --log-file "$W/wallet.log" --non-interactive >/dev/null 2>&1 & WPID=$!
for i in $(seq 90); do
  curl -s -m 2 http://127.0.0.1:$WRPC/json_rpc -d '{}' >/dev/null && break
  [ "$i" = 90 ] && { echo "   wallet service did not answer within 180s; see $W/wallet.log"; exit 1; }
  sleep 2
done
for n in v1 v2; do j $WRPC create_wallet "{\"filename\":\"$n\",\"password\":\"\",\"language\":\"English\"}" >/dev/null; j $WRPC close_wallet >/dev/null; done
j $WRPC open_wallet '{"filename":"v2","password":""}' >/dev/null; A2=$(j $WRPC get_address | python3 -c 'import sys,json;print(json.load(sys.stdin)["result"]["address"])')
j $WRPC close_wallet >/dev/null; j $WRPC open_wallet '{"filename":"v1","password":""}' >/dev/null
A1=$(j $WRPC get_address | python3 -c 'import sys,json;print(json.load(sys.stdin)["result"]["address"])')
echo "   ASK THE OWNER TO FUND wallet v1 from the faucet:   faucet.py send $A1 2"
echo "== 4. waiting for 2 test coins to arrive and unlock (10 blocks)"
while :; do j $WRPC refresh >/dev/null; B=$(j $WRPC get_balance | python3 -c 'import sys,json;r=json.load(sys.stdin)["result"];print(r["unlocked_balance"])'); [ "$B" -ge 1500000000000 ] && break; echo "   unlocked $B"; sleep 60; done
echo "== 5. transfer 1 test coin v1 -> v2 (FCMP++ transaction)"
R=$(j $WRPC transfer "{\"destinations\":[{\"address\":\"$A2\",\"amount\":1000000000000}]}")
TX=$(echo "$R" | python3 -c 'import sys,json;print(json.load(sys.stdin)["result"]["tx_hash"])' 2>/dev/null) || { echo "   transfer failed, wallet replied: $R"; echo "RESULT: FAIL (transfer)"; exit 1; }
echo "   tx $TX"
# A just-sent transaction can be hidden from get_transactions while it is still
# being relayed privately, so "not found yet" means keep waiting, not failure.
for i in $(seq 60); do
  C=$(curl -s http://127.0.0.1:$RPC/get_transactions -d "{\"txs_hashes\":[\"$TX\"]}" | python3 -c 'import sys,json;t=(json.load(sys.stdin).get("txs") or [None])[0];print(0 if t is None or t["in_pool"] else t["block_height"])' 2>/dev/null || echo 0)
  [ "$C" != 0 ] && break
  [ "$i" = 60 ] && { echo "   tx $TX not confirmed within 30 minutes"; echo "RESULT: FAIL (confirmation)"; exit 1; }
  sleep 30
done
echo "   confirmed in block $C"
j $WRPC close_wallet >/dev/null; j $WRPC open_wallet '{"filename":"v2","password":""}' >/dev/null; j $WRPC refresh >/dev/null
B2=$(j $WRPC get_balance | python3 -c 'import sys,json;print(json.load(sys.stdin)["result"]["balance"])')
echo "   wallet v2 balance $B2"; [ "$B2" = 1000000000000 ] && echo "RESULT: PASS (external node synced; FCMP++ transfer confirmed and received)" || { echo "RESULT: FAIL"; exit 1; }
