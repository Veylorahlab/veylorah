#!/bin/sh
# Copyright (c) 2026, The Veylorah Project
#
# The daemon verifies post-quantum (experimental, testnet only) payments; it must not
# contain the wallet's half (keys, note encryption, prover). The one Rust library holds
# both, and the daemon's link drops what the daemon does not reference. This checks the
# result: the verifier's entry points are there, nothing of the wallet's half is.
#
# usage: tests/pq/daemon-has-no-prover.sh DAEMON [WALLET]
#   DAEMON  a veylorahd for an ELF target, not stripped
#   WALLET  optional: a wallet binary, which must contain the wallet's half
set -eu
daemon=${1:?usage: daemon-has-no-prover.sh DAEMON [WALLET]}
symbols=$(nm -C "$daemon")
echo "$symbols" | grep -q ' vey_pq_verify$' || { echo "FAIL: the daemon has no verifier" >&2; exit 1; }
found=$(echo "$symbols" | grep -E 'vey_pq_wallet_|veylorah_pq::prover|ml_kem::|x25519_dalek::|aes_gcm::' || true)
if [ -n "$found" ]; then
  echo "FAIL: the daemon contains wallet code:" >&2
  echo "$found" | head -10 >&2
  exit 1
fi
echo "daemon: verifier present, no wallet or prover code"
if [ -n "${2:-}" ]; then
  nm "$2" | grep -q ' vey_pq_wallet_pay$' || { echo "FAIL: the wallet has no prover" >&2; exit 1; }
  echo "wallet: prover present"
fi
