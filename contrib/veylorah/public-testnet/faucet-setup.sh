#!/usr/bin/env bash
# One-time faucet wallet setup on the seed VPS (testnet coins only).
#   sudo bash faucet-setup.sh
# Creates, readable ONLY by user veytest (mode 0600):
#   /var/lib/veylorah-testnet/faucet.wallet-password   wallet file password
# and the faucet wallet. Passwords never appear on a command line.
set -euo pipefail
D=/var/lib/veylorah-testnet; B=/opt/veylorah-testnet/current/bin; U=veytest
[ "$(id -u)" = 0 ] || { echo "run with sudo"; exit 1; }
[ -f "$D/.veylorah-public-fcmp-testnet" ] || { echo "testnet not installed (run deploy-testnet.sh first)"; exit 1; }
[ -e "$D/faucet" ] && { echo "faucet wallet already exists: $D/faucet"; exit 1; }
umask 077
head -c 24 /dev/urandom | base64 | tr -d '/+=' > "$D/faucet.wallet-password"
chown $U:$U "$D/faucet.wallet-password"; chmod 600 "$D/faucet.wallet-password"
runuser -u $U -- "$B/veylorah-wallet-cli" --testnet --offline --generate-new-wallet "$D/faucet" \
  --password-file "$D/faucet.wallet-password" --mnemonic-language English --command address | grep -o 'M[1-9A-HJ-NP-Za-km-z]\{94\}' | head -1 > "$D/faucet.address"
chown $U:$U "$D/faucet.address"
echo "faucet address: $(cat "$D/faucet.address")"
cat <<EOT
Start the faucet wallet RPC (loopback only; no secret on any command line):
  cd $D && sudo -u $U $B/veylorah-wallet-rpc --testnet --daemon-address 127.0.0.1:48081 \\
     --rpc-bind-ip 127.0.0.1 --rpc-bind-port 48083 --wallet-file $D/faucet --password-file $D/faucet.wallet-password \\
     --log-file $D/faucet-rpc.log --non-interactive --detach
  The wallet RPC then creates a random digest login in $D/veylorah-wallet-rpc.48083.login (mode 0600, user $U).
Pay out with:
  sudo -u $U python3 /opt/veylorah-testnet/current/faucet.py send <tester M... address> 2
EOT
