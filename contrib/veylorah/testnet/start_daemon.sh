#!/bin/bash
# Private, offline Veylorah testnet node bound to 127.0.0.1 only.
BIN=${BIN:-/build/veylorah/build/release/bin}
D=${D:-/build/vtest/node}
mkdir -p "$D"
exec "$BIN/veylorahd" --testnet --offline --non-interactive \
  --data-dir "$D" --log-file "$D/veylorahd.log" --log-level 1 \
  --p2p-bind-ip 127.0.0.1 --p2p-bind-port 48080 --no-igd \
  --rpc-bind-ip 127.0.0.1 --rpc-bind-port 48081 --no-zmq \
  --disable-dns-checkpoints --fixed-difficulty 1 "$@"
