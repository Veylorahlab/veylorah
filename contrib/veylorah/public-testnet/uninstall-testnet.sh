#!/usr/bin/env bash
# Remove the PUBLIC FCMP++ TESTNET install, and ONLY it.
#   sudo bash uninstall-testnet.sh [--dry-run] [--keep-data]
# Removes: veylorah-testnet.service (+ unit file), /opt/veylorah-testnet,
# /var/lib/veylorah-testnet (unless --keep-data), user 'veytest', the ufw rules
# for 48080/48089 added by deploy-testnet.sh. Refuses to act on anything that
# does not carry the testnet marker. Never touches other units or mainnet.
set -uo pipefail
PREFIX=/opt/veylorah-testnet; DATA=/var/lib/veylorah-testnet; SVC=veylorah-testnet
SVC_FILE=/etc/systemd/system/$SVC.service; USER_NAME=veytest
DRY=0; KEEP=0
for a in "$@"; do case "$a" in --dry-run) DRY=1;; --keep-data) KEEP=1;; *) echo "unknown option $a"; exit 2;; esac; done
FAILS=0
ok()  { echo "[ OK ] $*"; }
bad() { FAILS=$((FAILS+1)); echo "[FAIL] $*"; }
run() { if [ $DRY = 1 ]; then echo "  (dry-run) $*"; else "$@" || { bad "step failed: $*"; return 1; }; fi; }
[ $DRY = 1 ] || [ "$(id -u)" = 0 ] || { echo "run with sudo (or --dry-run)"; exit 1; }
MAIN_BEFORE=$(systemctl show -p MainPID --value veylorah-node.service 2>/dev/null || echo none)
if [ -e "$SVC_FILE" ]; then
  if grep -q 'veylorah-public-fcmp-testnet' "$SVC_FILE"; then
    run systemctl disable --now --quiet $SVC && run rm -f "$SVC_FILE" && run systemctl daemon-reload && ok "unit $SVC stopped, disabled and removed (daemon-reload restarts no other unit)"
  else bad "$SVC_FILE is not a testnet unit: left untouched"; fi
else ok "no $SVC unit installed"; fi
if [ -e "$PREFIX" ]; then
  [ -f "$PREFIX/.veylorah-public-fcmp-testnet" ] && run rm -rf --one-file-system "$PREFIX" && ok "removed $PREFIX" || bad "$PREFIX has no testnet marker: left untouched"
fi
if [ -e "$DATA" ]; then
  if [ $KEEP = 1 ]; then ok "kept $DATA (--keep-data)"
  elif [ -f "$DATA/.veylorah-public-fcmp-testnet" ]; then run rm -rf --one-file-system "$DATA" && ok "removed $DATA"
  else bad "$DATA has no testnet marker: left untouched"; fi
fi
if id "$USER_NAME" >/dev/null 2>&1; then
  if [ "$(getent passwd $USER_NAME | cut -d: -f6)" = "$DATA" ] && ! pgrep -u $USER_NAME >/dev/null; then run userdel $USER_NAME && ok "removed user $USER_NAME"
  else bad "user $USER_NAME has a different home or running processes: left untouched"; fi
fi
if command -v ufw >/dev/null; then
  for p in 48080 48089; do ufw status 2>/dev/null | grep -q "^$p/tcp.*veylorah testnet" && run ufw delete allow $p/tcp >/dev/null && ok "ufw rule $p/tcp removed"; done
fi
MAIN_AFTER=$(systemctl show -p MainPID --value veylorah-node.service 2>/dev/null || echo none)
[ "$MAIN_AFTER" = "$MAIN_BEFORE" ] && ok "veylorah-node.service untouched (MainPID $MAIN_AFTER)" || bad "veylorah-node.service MainPID changed"
[ $FAILS = 0 ] && echo "RESULT: PASS$([ $DRY = 1 ] && echo ' (dry run)')" || { echo "RESULT: FAIL ($FAILS)"; exit 1; }
