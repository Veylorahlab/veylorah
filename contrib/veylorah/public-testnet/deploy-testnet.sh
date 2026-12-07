#!/usr/bin/env bash
# Veylorah PUBLIC FCMP++ TESTNET - one-shot deploy on the seed VPS.
#
#   sudo bash deploy-testnet.sh --package-sums-sha256 <hex> [--dry-run] [--miner-address <testnet M... address>] [--public-rpc] [--apply-firewall] [--reinstall] [--onion <address>.onion --onion-peer <peer>.onion:<port>]
#
# --package-sums-sha256 is the SHA-256 of this package's SHA256SUMS file, as
# published by the project OUTSIDE the package (release announcement). The
# list inside the package only shows that the files match each other; a
# replaced package carries a matching list. Check the downloaded archive
# against the published value before unpacking it, and pass the published
# value here. It is required for an install and optional with --dry-run.
#
# --onion also sends this node's own transactions (for example faucet
# payments) over Tor only. The node does not mine a transaction it is holding
# for Tor relay until it has passed it on, so it needs at least one Tor peer:
# give one with --onion-peer. Without a Tor peer, faucet payments stay in the
# pool and are never mined.
#
# Installs ONLY testnet software: user 'veytest', /opt/veylorah-testnet,
# /var/lib/veylorah-testnet, unit 'veylorah-testnet.service'. It never stops,
# restarts or reloads any other unit, never touches the mainnet node
# (veylorah-node.service, /home/administrator/veylorah-*), the stopped replay
# node (~/vey-replay, ports 58180/58181) or the Docker containers (80/443).
# Ports used: 48080/tcp public P2P, 127.0.0.1:48081 RPC,
# optional 48089/tcp restricted RPC. The faucet wallet RPC (manual, see README) uses 127.0.0.1:48083.
# Ends with a PASS/FAIL summary. Read-only status: bash check-testnet.sh
set -uo pipefail
# Character ranges in the checks below must mean the same on every system.
export LC_ALL=C
PKG_DIR="$(cd "$(dirname "$0")" && pwd)"
PREFIX=/opt/veylorah-testnet; DATA=/var/lib/veylorah-testnet; SVC=veylorah-testnet
SVC_FILE=/etc/systemd/system/${SVC}.service; USER_NAME=veytest
P2P_PORT=48080; RPC_PORT=48081; FAUCET_PORT=48083; RRPC_PORT=48089; ONION_PORT=48085
PROTECTED_PORTS="58080 58081 58082 58180 58181 80 443"
PROTECTED_UNITS="veylorah-node.service"
PROTECTED_PATHS="/home/administrator/veylorah-release /home/administrator/veylorah-mainnet-data /home/administrator/vey-replay"
DRY=0; PUBLIC_RPC=0; MINER=""; FW=0; REINSTALL=0; ONION=""; ONION_PEER=""; EXPECT_SUMS=""
while [ $# -gt 0 ]; do
  case "$1" in
    --dry-run) DRY=1;; --public-rpc) PUBLIC_RPC=1;; --apply-firewall) FW=1;; --reinstall) REINSTALL=1;;
    --miner-address) MINER="${2:-}"; shift;;
    --onion) ONION="${2:-}"; shift;;
    --onion-peer) ONION_PEER="${2:-}"; shift;;
    --package-sums-sha256) EXPECT_SUMS="${2:-}"; shift;;
    *) echo "unknown option $1"; exit 2;;
  esac; shift
done
PASS=(); FAILS=()
ok()   { PASS+=("$1"); echo "[ OK ] $1"; }
bad()  { FAILS+=("$1"); echo "[FAIL] $1"; }
summary() {
  echo; echo "================ SUMMARY ================"
  for p in "${PASS[@]}"; do echo "  ok   $p"; done
  for f in "${FAILS[@]}"; do echo "  FAIL $f"; done
  if [ ${#FAILS[@]} -eq 0 ]; then echo "RESULT: PASS$([ $DRY = 1 ] && echo ' (dry run, nothing changed)')"; exit 0; else echo "RESULT: FAIL"; exit 1; fi
}
cpuinfo() {
  echo "---- host CPU (for the report) ----"
  grep -m1 'model name' /proc/cpuinfo
  echo "flags: $(grep -m1 '^flags' /proc/cpuinfo | cut -d: -f2 | tr ' ' '\n' | grep -E '^(sse4_2|ssse3|aes|pclmulqdq|avx|avx2|bmi1|bmi2|adx|avx512f|sha_ni|vaes)$' | tr '\n' ' ')"
  [ -f "$PKG_DIR/BUILD-INFO" ] && grep -E '^(arch|portability)' "$PKG_DIR/BUILD-INFO" | sed 's/^/package /'
}
refuse() { bad "$1"; cpuinfo; echo "No further changes were made. If a partial install exists, remove it with: sudo bash uninstall-testnet.sh"; summary; }
run() { if [ $DRY = 1 ]; then echo "  (dry-run) $*"; else "$@" || refuse "install step failed: $*"; fi; }
listeners() { ss -Hltnp 2>/dev/null | awk -v p=":$1" '$4 ~ p"$"'; }

# ---- 0a. inputs -----------------------------------------------------------
# These values end up in a root-owned systemd unit and in install paths. Accept
# only the exact expected form, so no space, quote or line break can add an
# option or a directive.
if [ -n "$MINER" ]; then
  [[ "$MINER" =~ ^M[1-9A-HJ-NP-Za-km-z]{94}$ ]] || refuse "miner address must be a 95-character testnet address (starts with M, base58 characters only)"
fi
if [ -n "$ONION" ]; then
  [[ "$ONION" =~ ^[a-z2-7]{56}\.onion$ ]] || refuse "--onion needs a v3 onion address (56 characters + .onion)"
  [ -n "$ONION_PEER" ] || refuse "--onion needs --onion-peer <peer>.onion:<port>: without a Tor peer this node's own transactions (faucet payments) are never mined"
fi
if [ -n "$ONION_PEER" ]; then
  [ -n "$ONION" ] || refuse "--onion-peer is only used together with --onion"
  [[ "$ONION_PEER" =~ ^[a-z2-7]{56}\.onion:[0-9]{1,5}$ ]] || refuse "--onion-peer needs a v3 onion address and port (<56 characters>.onion:<port>)"
  [ "${ONION_PEER%%:*}" != "$ONION" ] || refuse "--onion-peer must be another node, not this node's own onion address"
fi
if [ -n "$EXPECT_SUMS" ]; then
  [[ "$EXPECT_SUMS" =~ ^[0-9a-f]{64}$ ]] || refuse "--package-sums-sha256 needs 64 lower-case hex characters"
elif [ $DRY = 0 ]; then
  refuse "--package-sums-sha256 <value published with the release> is required for an install"
fi
for f in VERSION REQUIRES-GLIBC SHA256SUMS; do [ -f "$PKG_DIR/$f" ] && [ ! -L "$PKG_DIR/$f" ] || refuse "package file $f is missing or is a link"; done
[[ "$(cat "$PKG_DIR/VERSION")" =~ ^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$ ]] || refuse "package VERSION has an unexpected form"
[[ "$(cat "$PKG_DIR/REQUIRES-GLIBC")" =~ ^GLIBC_[0-9]+(\.[0-9]+){1,2}$ ]] || refuse "package REQUIRES-GLIBC has an unexpected form"

# ---- 0. platform ----------------------------------------------------------
[ "$(uname -s)/$(uname -m)" = "Linux/x86_64" ] || refuse "Linux x86_64 required"
[ $DRY = 1 ] || [ "$(id -u)" = 0 ] || refuse "run with sudo (or --dry-run)"
command -v ss >/dev/null || refuse "'ss' (iproute2) is required for the port collision checks"
command -v systemctl >/dev/null || refuse "systemd is required"
GLIBC=$(ldd --version 2>/dev/null | head -1 | grep -o '[0-9]\+\.[0-9]\+$')
NEED=$(sed 's/GLIBC_//' "$PKG_DIR/REQUIRES-GLIBC")
[ "$(printf '%s\n%s\n' "$NEED" "$GLIBC" | sort -V | head -1)" = "$NEED" ] && ok "glibc $GLIBC >= $NEED" || refuse "glibc $GLIBC older than required $NEED"

# ---- 1. resources ---------------------------------------------------------
CPUS=$(nproc); MEM_MB=$(awk '/MemAvailable/{print int($2/1024)}' /proc/meminfo)
DISK_GB=$(df -P -BG /var/lib | awk 'NR==2{gsub("G","",$4); print $4}')
[ "$CPUS" -ge 2 ] && [ "$MEM_MB" -ge 4000 ] && [ "$DISK_GB" -ge 20 ] \
  && ok "resources: ${CPUS} CPU, ${MEM_MB} MB available, ${DISK_GB} GB free on /var/lib" \
  || refuse "resources too small: ${CPUS} CPU, ${MEM_MB} MB, ${DISK_GB} GB (need 2 CPU, 4000 MB, 20 GB)"

# ---- 2. snapshot of things that must stay untouched -----------------------
declare -A BEFORE_PID
for u in $PROTECTED_UNITS; do BEFORE_PID[$u]=$(systemctl show -p MainPID --value "$u" 2>/dev/null || echo none); done
DOCKER_BEFORE=$(command -v docker >/dev/null && docker ps --format '{{.Names}} {{.ID}} {{.Status}}' 2>/dev/null | sed 's/ Up .*//' | sort || true)
echo "protected units: $(for u in $PROTECTED_UNITS; do echo -n "$u MainPID=${BEFORE_PID[$u]} "; done)"

# ---- 3. collision checks --------------------------------------------------
for p in $PREFIX $DATA; do for q in $PROTECTED_PATHS; do case "$p" in "$q"*) refuse "path $p overlaps protected $q";; esac; done; done
[ -e "$PREFIX" ] && [ ! -f "$PREFIX/.veylorah-public-fcmp-testnet" ] && refuse "$PREFIX exists and is not a testnet install"
[ -e "$DATA" ] && [ ! -f "$DATA/.veylorah-public-fcmp-testnet" ] && refuse "$DATA exists and is not testnet data"
if [ -e "$SVC_FILE" ]; then
  grep -q 'veylorah-public-fcmp-testnet' "$SVC_FILE" || refuse "$SVC_FILE exists and is not ours"
  [ $REINSTALL = 1 ] || refuse "$SVC already installed; use --reinstall to upgrade it (check status with check-testnet.sh)"
fi
for p in $P2P_PORT $RPC_PORT $FAUCET_PORT $RRPC_PORT; do
  l=$(listeners $p)
  if [ -n "$l" ]; then
    if [ $REINSTALL = 1 ] && echo "$l" | grep -q 'veylorahd' && systemctl is-active --quiet $SVC; then :
    elif [ $REINSTALL = 1 ] && [ $p = $FAUCET_PORT ] && echo "$l" | grep -q 'veylorah-wallet'; then echo "note: faucet wallet RPC is running on $p (kept)"
    else refuse "port $p already in use: $l"; fi
  fi
done
for p in $P2P_PORT $RPC_PORT $FAUCET_PORT $RRPC_PORT; do case " $PROTECTED_PORTS " in *" $p "*) refuse "internal error: testnet port $p is protected";; esac; done
ok "no collision with mainnet/replay/docker paths, ports ($PROTECTED_PORTS) or units"

# ---- 4. package -----------------------------------------------------------
# The list is trusted only if it is the one the project published.
SUMS_ACTUAL=$(sha256sum "$PKG_DIR/SHA256SUMS" | cut -c1-64)
if [ -n "$EXPECT_SUMS" ]; then
  [ "$SUMS_ACTUAL" = "$EXPECT_SUMS" ] && ok "SHA256SUMS is the published one ($SUMS_ACTUAL)" || refuse "SHA256SUMS ($SUMS_ACTUAL) is not the published one ($EXPECT_SUMS)"
else
  echo "note: dry run without --package-sums-sha256; this package's SHA256SUMS hashes to $SUMS_ACTUAL (compare it with the published value)"
fi
( cd "$PKG_DIR" && sha256sum -c --quiet SHA256SUMS ) && ok "package files match SHA256SUMS" || refuse "SHA256SUMS verification failed"
# Everything that gets installed must be in the list: an extra file would be copied unchecked.
UNLISTED=$( cd "$PKG_DIR" && { find bin libexec lib \( -type f -o -type l \) -print; printf '%s\n' faucet.py faucet-setup.sh check-testnet.sh uninstall-testnet.sh README-TESTNET.md; } | sort -u | while IFS= read -r f; do grep -qF -- "  $f" SHA256SUMS || grep -qF -- " *$f" SHA256SUMS || printf '%s ' "$f"; done )
[ -z "$UNLISTED" ] && ok "every file to be installed is listed in SHA256SUMS" || refuse "files not listed in SHA256SUMS: $UNLISTED"
# Probe: copy to a world-readable temp dir and run ONLY '--version', as the
# unprivileged user 'nobody', with a 20 s timeout. It can never start a daemon.
command -v setpriv >/dev/null || refuse "'setpriv' (util-linux) is required for the unprivileged probe"
PROBE=$(mktemp -d /tmp/veylorah-testnet-probe.XXXXXX)
cp -a "$PKG_DIR/bin" "$PKG_DIR/libexec" "$PKG_DIR/lib" "$PROBE/" && chmod 755 "$PROBE" && chmod -R a+rX "$PROBE"
NOGROUP=$(getent group nogroup >/dev/null && echo nogroup || echo nobody)
VOUT=$(cd / && timeout 20 setpriv --reuid=nobody --regid=$NOGROUP --clear-groups --inh-caps=-all "$PROBE/bin/veylorahd" --version 2>&1); VRC=$?
rm -rf "$PROBE"
[ $VRC = 124 ] && refuse "binary probe timed out (20 s)"
[ $VRC = 0 ] && ok "binary runs on this host as 'nobody': $(echo "$VOUT" | head -1)" || refuse "package binary does not run on this host (exit $VRC): $(echo "$VOUT" | tail -1)"
echo "$VOUT" | grep -q 'PUBLIC FCMP++ TESTNET build' && ok "binary identifies as the testnet-only build (refuses mainnet)" || refuse "binary is not the public-testnet build"
if [ -n "$ONION" ]; then
  ss -Hltn 2>/dev/null | awk '{print $4}' | grep -q '127.0.0.1:9050$' && ok "Tor SOCKS proxy listening on 127.0.0.1:9050" || refuse "--onion needs Tor running with its SOCKS proxy on 127.0.0.1:9050"
  [ -z "$(listeners $ONION_PORT)" ] || [ $REINSTALL = 1 ] || refuse "port $ONION_PORT already in use"
fi

# ---- 5. install -----------------------------------------------------------
id "$USER_NAME" >/dev/null 2>&1 || run useradd --system --home-dir "$DATA" --shell /usr/sbin/nologin --user-group "$USER_NAME"
VER=$(cat "$PKG_DIR/VERSION")
run install -d -m 0755 "$PREFIX" "$PREFIX/$VER"
# Reinstalling the same version over a running node fails with "Text file busy": stop it first.
if [ $REINSTALL = 1 ] && [ -d "$PREFIX/$VER" ] && systemctl is-active --quiet $SVC; then run systemctl stop $SVC; fi
run cp -a "$PKG_DIR/bin" "$PKG_DIR/libexec" "$PKG_DIR/lib" "$PREFIX/$VER/"
run cp -a "$PKG_DIR/faucet.py" "$PKG_DIR/faucet-setup.sh" "$PKG_DIR/check-testnet.sh" "$PKG_DIR/uninstall-testnet.sh" "$PKG_DIR/README-TESTNET.md" "$PREFIX/$VER/"
run ln -sfn "$PREFIX/$VER" "$PREFIX/current"
run touch "$PREFIX/.veylorah-public-fcmp-testnet"
run install -d -m 0750 -o "$USER_NAME" -g "$USER_NAME" "$DATA" "$DATA/node"
run touch "$DATA/.veylorah-public-fcmp-testnet"
ok "installed $VER to $PREFIX (data in $DATA, user $USER_NAME)"

ARGS="--testnet --non-interactive --data-dir $DATA/node --log-file $DATA/node/veylorahd.log --max-log-file-size 104857600 --p2p-bind-ip 0.0.0.0 --p2p-bind-port $P2P_PORT --rpc-bind-ip 127.0.0.1 --rpc-bind-port $RPC_PORT --no-zmq --no-igd --out-peers 16 --in-peers 64"
[ $PUBLIC_RPC = 1 ] && ARGS="$ARGS --rpc-restricted-bind-ip 0.0.0.0 --rpc-restricted-bind-port $RRPC_PORT --confirm-external-bind"
[ -n "$MINER" ] && ARGS="$ARGS --start-mining $MINER --mining-threads 1"
[ -n "$ONION" ] && ARGS="$ARGS --tx-proxy tor,127.0.0.1:9050,16 --anonymous-inbound $ONION:$ONION_PORT,127.0.0.1:$ONION_PORT,25 --add-peer $ONION_PEER"
UNIT="# veylorah-public-fcmp-testnet (generated by deploy-testnet.sh)
[Unit]
Description=Veylorah PUBLIC FCMP++ TESTNET node (testnet only; independent of veylorah-node.service)
After=network-online.target
Wants=network-online.target

[Service]
User=$USER_NAME
Group=$USER_NAME
ExecStart=$PREFIX/current/bin/veylorahd $ARGS
Restart=on-failure
RestartSec=30
Nice=10
CPUQuota=200%
MemoryMax=3G
IOWeight=50
LimitNOFILE=8192
NoNewPrivileges=yes
PrivateTmp=yes
PrivateDevices=yes
ProtectSystem=strict
ProtectHome=yes
ProtectKernelTunables=yes
ProtectKernelModules=yes
ProtectControlGroups=yes
RestrictSUIDSGID=yes
RestrictNamespaces=yes
LockPersonality=yes
ReadWritePaths=$DATA
CapabilityBoundingSet=
AmbientCapabilities=
RestrictAddressFamilies=AF_INET AF_INET6 AF_UNIX

[Install]
WantedBy=multi-user.target
"
if [ $DRY = 1 ]; then echo "----- $SVC_FILE -----"; echo "$UNIT"; else echo "$UNIT" > "$SVC_FILE" || refuse "cannot write $SVC_FILE"; fi
# A brand-new unit file is loaded on demand by 'systemctl start', so no
# manager reload is needed on first install. On --reinstall the changed file
# needs 'daemon-reload'; that re-reads unit files but restarts no other unit.
[ $REINSTALL = 1 ] && run systemctl daemon-reload
run systemctl enable --quiet $SVC
if [ $REINSTALL = 1 ]; then run systemctl restart $SVC; else run systemctl start $SVC; fi
ok "unit $SVC written and started (CPUQuota=200%, MemoryMax=3G, Nice=10, IOWeight=50)"

# ---- 6. firewall ----------------------------------------------------------
echo "firewall: public port $P2P_PORT/tcp$([ $PUBLIC_RPC = 1 ] && echo " and $RRPC_PORT/tcp"); RPC $RPC_PORT and faucet $FAUCET_PORT stay on 127.0.0.1"
echo "  ufw allow $P2P_PORT/tcp comment 'veylorah testnet p2p'"
if [ $FW = 1 ] && command -v ufw >/dev/null; then
  run ufw allow $P2P_PORT/tcp comment 'veylorah testnet p2p' >/dev/null
  [ $PUBLIC_RPC = 1 ] && run ufw allow $RRPC_PORT/tcp comment 'veylorah testnet restricted rpc' >/dev/null
  ok "ufw rule(s) added"
fi

# ---- 7. post-checks -------------------------------------------------------
if [ $DRY = 0 ]; then
  for _ in $(seq 1 60); do curl -s --max-time 2 http://127.0.0.1:$RPC_PORT/get_info >/dev/null 2>&1 && break; sleep 2; done
  INFO=$(curl -s --max-time 5 http://127.0.0.1:$RPC_PORT/get_info || true)
  echo "$INFO" | grep -q '"nettype": "testnet"' && ok "testnet node answering on 127.0.0.1:$RPC_PORT ($(echo "$INFO" | grep -o '"height": [0-9]*'))" || bad "testnet node not answering on 127.0.0.1:$RPC_PORT (see $DATA/node/veylorahd.log)"
  [ -n "$(listeners $P2P_PORT)" ] && ok "P2P listening on $P2P_PORT" || bad "P2P port $P2P_PORT not listening"
  if listeners $RPC_PORT | grep -q '127.0.0.1:' && ! listeners $RPC_PORT | awk '{print $4}' | grep -qv '^127.0.0.1:'; then ok "RPC bound to 127.0.0.1 only"; else bad "RPC 48081 not loopback-only: $(listeners $RPC_PORT)"; fi
fi
for u in $PROTECTED_UNITS; do
  AFTER=$(systemctl show -p MainPID --value "$u" 2>/dev/null || echo none)
  [ "$AFTER" = "${BEFORE_PID[$u]}" ] && ok "$u untouched (MainPID ${AFTER})" || bad "$u MainPID changed ${BEFORE_PID[$u]} -> $AFTER"
done
DOCKER_AFTER=$(command -v docker >/dev/null && docker ps --format '{{.Names}} {{.ID}} {{.Status}}' 2>/dev/null | sed 's/ Up .*//' | sort || true)
[ "$DOCKER_AFTER" = "$DOCKER_BEFORE" ] && ok "docker containers unchanged" || bad "docker container list changed"
summary
