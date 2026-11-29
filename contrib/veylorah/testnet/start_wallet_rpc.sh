#!/bin/bash
BIN=${BIN:-/build/veylorah/build/release/bin}
W=${W:-/build/vtest/wallets}
mkdir -p "$W"
exec "$BIN/veylorah-wallet-rpc" --testnet --daemon-address 127.0.0.1:48081 --trusted-daemon \
  --rpc-bind-ip 127.0.0.1 --rpc-bind-port 48090 --disable-rpc-login --wallet-dir "$W" \
  --log-file "$W/wallet-rpc.log" --log-level 1 --non-interactive "$@"
