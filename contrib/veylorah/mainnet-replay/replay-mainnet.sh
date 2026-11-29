#!/bin/bash
# Veylorah mainnet replay: sync THIS candidate build against the live mainnet in a separate data dir,
# then prove that it reproduces the live chain and its issuance.
#
# usage (owner, on the owner's server; read-only towards the live node):
#   replay-mainnet.sh --bin DIR --ref-rpc HOST:PORT --data-dir DIR --peer HOST:PORT [--peer ...] [options]
#
#   --bin DIR          candidate bin dir (veylorahd [, veylorah-blockchain-import])
#   --ref-rpc H:P      RPC of a node running the LIVE binary (reference), e.g. 127.0.0.1:58081. Read-only.
#   --data-dir DIR     NEW data dir for the candidate. Refused if it holds a chain this script did not create.
#   --peer H:P         P2P peer(s) to sync from (exclusive), e.g. 85.190.118.134:58080
#   --import FILE      offline route instead of P2P: veylorah-blockchain-import FILE (verification on)
#   --nettype NET      mainnet (default) | testnet
#   --p2p-port N       candidate P2P port (default 58180), bound to 127.0.0.1
#   --rpc-port N       candidate RPC port (default 58181), bound to 127.0.0.1
#   --stall-min N      FAIL if the candidate height does not move for N minutes (default 20)
#   --timeout-min N    FAIL if not at the reference tip after N minutes (default 1440)
#   --daemon-arg ARG   extra candidate daemon argument (repeatable; local tests only)
#   --import-arg ARG   extra veylorah-blockchain-import argument (repeatable; local tests only)
#   --keep-running     leave the candidate daemon running afterwards
#
# PASS requires: replay_compare.py prints IDENTICAL for [0, tip) and issuance.py prints
# ISSUANCE MODEL MATCHES FROM GENESIS on the candidate (and, with --issuance-ref, on the reference too).
#
# Safety: never stops, restarts or writes to the reference node; refuses a data dir that is in use by a
# running daemon or that holds a chain it did not create (the candidate migrates LMDB v5 -> v6 one-way);
# refuses busy ports; RPC and P2P listen on 127.0.0.1 only; no ZMQ, no IGD, exclusive peers only.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
BIN='' REF='' DATA='' IMPORT='' NET=mainnet P2P=58180 RPC=58181 STALL=20 TIMEOUT=1440 KEEP=0 ISSREF=0
PEERS=() EXTRA=() IEXTRA=()
while [ $# -gt 0 ]; do
  case "$1" in
    --bin) BIN=$2; shift 2;; --ref-rpc) REF=$2; shift 2;; --data-dir) DATA=$2; shift 2;;
    --peer) PEERS+=("$2"); shift 2;; --import) IMPORT=$2; shift 2;; --nettype) NET=$2; shift 2;;
    --p2p-port) P2P=$2; shift 2;; --rpc-port) RPC=$2; shift 2;; --stall-min) STALL=$2; shift 2;;
    --timeout-min) TIMEOUT=$2; shift 2;; --daemon-arg) EXTRA+=("$2"); shift 2;; --import-arg) IEXTRA+=("$2"); shift 2;;
    --keep-running) KEEP=1; shift;; --issuance-ref) ISSREF=1; shift;;
    *) echo "unknown argument: $1"; exit 2;;
  esac
done
fail() { echo "FAIL: $*"; echo "RESULT: FAIL"; exit 1; }
[ -n "$BIN" ] && [ -x "$BIN/veylorahd" ] || fail "--bin must contain veylorahd"
[ -n "$REF" ] || fail "--ref-rpc is required"
[ -n "$DATA" ] || fail "--data-dir is required"
[ -n "$IMPORT" ] || [ ${#PEERS[@]} -gt 0 ] || fail "give --peer (P2P sync) or --import FILE"
case "$NET" in mainnet) NETARG=();; testnet) NETARG=(--testnet);; *) fail "--nettype mainnet|testnet";; esac
DATA=$(realpath -m "$DATA")
MARK="$DATA/.veylorah-fcmp-replay"
rpcj() { python3 - "$1" "$2" <<'PY'
import json, sys, urllib.request
host, _, p = sys.argv[1].rpartition(":")
r = json.load(urllib.request.urlopen(urllib.request.Request(f"http://{host or '127.0.0.1'}:{p}/json_rpc",
    json.dumps({"jsonrpc": "2.0", "id": "0", "method": sys.argv[2]}).encode(), {"Content-Type": "application/json"}), timeout=60))
print(json.dumps(r.get("result", {})))
PY
}
field() { python3 -c "import json,sys; print(json.loads(sys.argv[1]).get(sys.argv[2], ''))" "$1" "$2"; }

echo "== candidate: $("$BIN/veylorahd" --version 2>&1 | head -1)"
echo "== reference RPC $REF; nettype $NET; data dir $DATA"
# 1. reference must answer and be on the expected network (read-only)
RI=$(rpcj "$REF" get_info) || fail "reference RPC $REF not reachable"
[ "$(field "$RI" nettype)" = "$NET" ] || fail "reference is on '$(field "$RI" nettype)', expected $NET"
# 2. data dir: never one in use, never a chain this script did not create
for pid in $(pgrep -x veylorahd); do
  d=$(tr '\0' '\n' < /proc/$pid/cmdline | awk 'f{print; exit} /^--data-dir$/{f=1}' | sed 's/^--data-dir=//')
  [ -n "$d" ] && [ "$(realpath -m "$d")" = "$DATA" ] && fail "data dir is in use by running veylorahd pid $pid"
done
for sub in lmdb testnet/lmdb stagenet/lmdb; do
  if [ -e "$DATA/$sub/data.mdb" ] && [ ! -e "$MARK" ]; then fail "$DATA holds a chain this script did not create (live data?)"; fi
done
if [ -n "$(ls -A "$DATA" 2>/dev/null)" ] && [ ! -e "$MARK" ]; then fail "$DATA is not empty and was not created by this script"; fi
mkdir -p "$DATA" && touch "$MARK" || fail "cannot create $DATA"
# 3. ports free
for p in "$P2P" "$RPC"; do
  python3 -c "import socket,sys; s=socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(('127.0.0.1', int(sys.argv[1])))" "$p" 2>/dev/null \
    || fail "port $p is in use"
done
# 4. offline route: import with verification
COMMON=("${NETARG[@]}" --data-dir "$DATA" --log-file "$DATA/candidate.log" --non-interactive --no-zmq --no-igd
        --rpc-bind-ip 127.0.0.1 --rpc-bind-port "$RPC" --p2p-bind-ip 127.0.0.1 --p2p-bind-port "$P2P" --hide-my-port
        --disable-dns-checkpoints "${EXTRA[@]}")
if [ -n "$IMPORT" ]; then
  [ -x "$BIN/veylorah-blockchain-import" ] || fail "veylorah-blockchain-import not in $BIN"
  echo "== importing $IMPORT (verification on)"
  "$BIN/veylorah-blockchain-import" "${NETARG[@]}" "${IEXTRA[@]}" --data-dir "$DATA" --input-file "$IMPORT" > "$DATA/import.log" 2>&1 \
    || { tail -n 20 "$DATA/import.log"; fail "import failed"; }
  grep -q "verification failed" "$DATA/import.log" && { grep -m3 "verification failed" "$DATA/import.log"; fail "import rejected a block (verification failed)"; }
  "$BIN/veylorahd" "${COMMON[@]}" --offline --detach --pidfile "$DATA/candidate.pid" > /dev/null 2>&1 || fail "candidate did not start"
else
  PA=(); for p in "${PEERS[@]}"; do PA+=(--add-exclusive-node "$p"); done
  "$BIN/veylorahd" "${COMMON[@]}" "${PA[@]}" --detach --pidfile "$DATA/candidate.pid" > /dev/null 2>&1 || fail "candidate did not start"
fi
stop_candidate() { [ "$KEEP" = 1 ] && return; python3 -c "
import json,urllib.request; urllib.request.urlopen(urllib.request.Request('http://127.0.0.1:$RPC/stop_daemon', b'{}', {'Content-Type':'application/json'}), timeout=30)" >/dev/null 2>&1
  for _ in $(seq 120); do [ -e "$DATA/candidate.pid" ] && kill -0 "$(cat "$DATA/candidate.pid")" 2>/dev/null || break; sleep 1; done; }
trap stop_candidate EXIT
for _ in $(seq 120); do rpcj "127.0.0.1:$RPC" get_info > /dev/null 2>&1 && break; sleep 1; done
rpcj "127.0.0.1:$RPC" get_info > /dev/null 2>&1 || fail "candidate RPC did not come up (see $DATA/candidate.log)"
# 5. wait for the reference tip
start=$(date +%s); last=-1; moved=$start
while :; do
  ch=$(field "$(rpcj "127.0.0.1:$RPC" get_info 2>/dev/null || echo '{}')" height); ch=${ch:-0}
  rh=$(field "$(rpcj "$REF" get_info 2>/dev/null || echo '{}')" height); [ -n "$rh" ] || fail "reference RPC lost"
  now=$(date +%s)
  [ "$ch" != "$last" ] && { last=$ch; moved=$now; echo "   $(date -u +%H:%M:%S) candidate $ch / reference $rh"; }
  [ "$ch" -ge "$rh" ] && break
  [ $((now - moved)) -gt $((STALL * 60)) ] && { tail -n 30 "$DATA/candidate.log"; fail "candidate stalled at $ch (reference $rh)"; }
  [ $((now - start)) -gt $((TIMEOUT * 60)) ] && fail "timeout: candidate $ch, reference $rh"
  sleep 10
done
# 6. compare the common prefix [0, tip) and the issuance
END=$(( ch < rh ? ch : rh ))
echo "== replay_compare [0,$END)"
python3 "$HERE/replay_compare.py" "$REF" "127.0.0.1:$RPC" "$END" | tee "$DATA/replay_compare.txt"
grep -qx IDENTICAL "$DATA/replay_compare.txt" || fail "chains differ"
echo "== issuance model on the candidate"
python3 "$HERE/issuance.py" "127.0.0.1:$RPC" "$END" | tee "$DATA/issuance_candidate.txt"
grep -qx "ISSUANCE MODEL MATCHES FROM GENESIS" "$DATA/issuance_candidate.txt" || fail "issuance model mismatch on the candidate"
if [ "$ISSREF" = 1 ]; then
  echo "== issuance model on the reference"
  python3 "$HERE/issuance.py" "$REF" "$END" | tee "$DATA/issuance_reference.txt"
  grep -qx "ISSUANCE MODEL MATCHES FROM GENESIS" "$DATA/issuance_reference.txt" || fail "issuance model mismatch on the reference"
fi
echo "IDENTICAL [0,$END)"
echo "ISSUANCE MODEL MATCHES"
echo "RESULT: PASS"
