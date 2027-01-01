#!/bin/sh
# Remove the hashrate monitor timer and program. The website page and nav links stay;
# the install printed the undo commands for those (backups end in .before-hashrate-page).
set -eu
[ "$(id -u)" -eq 0 ] || { echo "Run with sudo."; exit 1; }
systemctl disable --now vey-hashrate.timer 2>/dev/null || true
rm -f /etc/systemd/system/vey-hashrate.service /etc/systemd/system/vey-hashrate.timer
systemctl daemon-reload
rm -rf /opt/vey-hashrate
echo "Removed the timer and /opt/vey-hashrate. Kept /etc/vey-hashrate (config, Telegram secret) and /var/lib/vey-hashrate."
