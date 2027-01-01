#!/bin/sh
# Veylorah hashrate dashboard and alerts: installer for the website server.
#   sudo sh install.sh            install (or update) and run once
#   sudo sh install.sh --check    show what would happen, change nothing
# It adds only its own files and its own systemd timer. No other service is touched.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
WEBROOT=${VEY_WEBROOT:-/home/administrator/veylorah/Veylorah-Mainnet-Candidate/website}
CHECK=0; [ "${1:-}" = "--check" ] && CHECK=1

[ "$(id -u)" -eq 0 ] || { echo "Run with sudo."; exit 1; }
command -v python3 >/dev/null || { echo "python3 is needed."; exit 1; }
[ -f "$WEBROOT/index.html" ] || { echo "Website not found at $WEBROOT (set VEY_WEBROOT)."; exit 1; }
command -v systemctl >/dev/null || { echo "systemd is needed."; exit 1; }

echo "== Checking files"
( cd "$HERE" && sha256sum -c SHA256SUMS ) || { echo "Checksum mismatch. Nothing changed."; exit 1; }

RUN_USER=$(stat -c %U "$WEBROOT")
RUN_GROUP=$(stat -c %G "$WEBROOT")
echo "== The monitor will run as $RUN_USER:$RUN_GROUP (owner of the website folder)"

echo "== Node RPC check"
if python3 - <<'EOF'
import json, urllib.request
r = urllib.request.urlopen(urllib.request.Request("http://127.0.0.1:58081/json_rpc",
    data=json.dumps({"jsonrpc":"2.0","id":"0","method":"get_info"}).encode(),
    headers={"Content-Type":"application/json"}), timeout=10)
i = json.load(r)["result"]
print("   node height", i["height"], "difficulty", i.get("difficulty"), "nettype", i.get("nettype"))
EOF
then :; else echo "   WARNING: the node RPC on 127.0.0.1:58081 did not answer. Set node_rpc in /etc/vey-hashrate/config.json."; fi

echo "== Website page (dry run)"
VEY_WEBROOT="$WEBROOT" python3 -I "$HERE/make-hashrate-page.py" --check

if [ "$CHECK" -eq 1 ]; then echo "CHECK done. Nothing changed."; exit 0; fi

echo "== Installing program"
install -d -m 0755 /opt/vey-hashrate
install -m 0755 "$HERE/vey_hashrate.py" /opt/vey-hashrate/vey_hashrate.py
install -d -m 0755 /etc/vey-hashrate
if [ ! -f /etc/vey-hashrate/config.json ]; then
  sed "s#/home/administrator/veylorah/Veylorah-Mainnet-Candidate/website#$WEBROOT#" "$HERE/config.example.json" > /etc/vey-hashrate/config.json
  chmod 0644 /etc/vey-hashrate/config.json
  echo "   wrote /etc/vey-hashrate/config.json"
else
  echo "   kept existing /etc/vey-hashrate/config.json"
fi
if [ ! -f /etc/vey-hashrate/telegram.json ]; then
  install -m 0600 -o root -g root "$HERE/telegram.example.json" /etc/vey-hashrate/telegram.json
  echo "   wrote empty /etc/vey-hashrate/telegram.json (root only). Add bot_token and chat_id to get Telegram alerts."
else
  chown root:root /etc/vey-hashrate/telegram.json; chmod 0600 /etc/vey-hashrate/telegram.json
  echo "   kept existing /etc/vey-hashrate/telegram.json (root only)"
fi

echo "== Installing systemd timer"
sed -e "s#@RUN_USER@#$RUN_USER#" -e "s#@RUN_GROUP@#$RUN_GROUP#" -e "s#@WEBROOT@#$WEBROOT#" \
  "$HERE/systemd/vey-hashrate.service" > /etc/systemd/system/vey-hashrate.service
install -m 0644 "$HERE/systemd/vey-hashrate.timer" /etc/systemd/system/vey-hashrate.timer
systemctl daemon-reload

echo "== Website page"
VEY_WEBROOT="$WEBROOT" python3 -I "$HERE/make-hashrate-page.py"

echo "== First run"
systemctl start vey-hashrate.service || true
systemctl enable --now vey-hashrate.timer
journalctl -u vey-hashrate.service -n 15 --no-pager || true
echo
echo "Installed. Page: https://veylorah.co.uk/hashrate.html"
echo "Logs:   journalctl -u vey-hashrate.service -n 50"
echo "Alerts: $(printf %s /var/log/vey-hashrate/alerts.log)"
echo "Find a pool's stats API: python3 /opt/vey-hashrate/vey_hashrate.py --probe https://vey.rellik.dev"
