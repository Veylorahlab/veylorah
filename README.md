# Veylorah hashrate dashboard and alerts

A small monitor for the website server. Every 5 minutes it:

- reads the network difficulty and the last 720 blocks from the local VEY node
  (RPC `http://127.0.0.1:58081`, methods `get_info` and `get_block_headers_range`);
- reads the public statistics of each pool in `/etc/vey-hashrate/config.json`;
- works out each pool's share of the network hashrate (difficulty / 120 s), its share of
  the blocks found in the last 24 hours where the pool publishes its blocks, and the
  remainder as "Unknown / solo / other pools";
- writes `hashrate.json` into the website folder; the page `/hashrate.html` shows it;
- raises alerts.

Python 3 standard library only. No packages to install.

## Alerts

| Alert | When |
|---|---|
| Pool share | any single pool, or the largest identified miner, is above `share_alert_percent` (default 40) by hashrate or by blocks found in the window |
| Reorg | a reorganisation replaced `reorg_alert_depth` (default 3) or more blocks. Shallower ones are logged only |
| Node down | the local node RPC does not answer |

Every alert is written to the journal and to `/var/log/vey-hashrate/alerts.log`. A condition
that lasts is repeated every `alert_cooldown_minutes` (default 360); a cleared message is
sent when it ends.

Telegram is optional. Put the bot token and chat id into `/etc/vey-hashrate/telegram.json`
(owner root, mode 600; the installer creates it empty). systemd hands it to the monitor with
`LoadCredential`, so the monitor user never needs read access to the file itself. The token
is never logged or written anywhere else. Test it with:

    sudo systemd-run --wait --pipe -p LoadCredential=telegram:/etc/vey-hashrate/telegram.json \
      -p User=$(stat -c %U /home/administrator/veylorah/Veylorah-Mainnet-Candidate/website) \
      python3 -I /opt/vey-hashrate/vey_hashrate.py --test-alert

## Pools

Pools are listed in `/etc/vey-hashrate/config.json`. A pool with `"type": "auto"` is probed at
the common stats paths (`/api/stats`, `/api/pool/stats`, `/pool/stats`, ...); the first path
that returns a hashrate is remembered. To find a pool's API by hand:

    python3 /opt/vey-hashrate/vey_hashrate.py --probe https://vey.rellik.dev

It lists the paths that answer and any API paths the pool's web page and scripts use, and
prints a config snippet. Then set, for that pool:

    "stats_url": "https://.../api/...",
    "hashrate_path": "pool.hashrate",
    "extra_stats_urls": ["https://.../second-port-stats"],   (optional, added together)
    "blocks_url": "https://.../api/blocks",                  (optional)
    "hashrate_multiplier": 1                                  (if the API is not in H/s)

The vey.rellik.dev page did not name its stats API when this was written (its SOLO port
4340 and PROP port 4341 are separate modes; if they have separate stats, list both with
`stats_url` and `extra_stats_urls`). The VEY P2Pool entry is present but disabled; enable it
once a VEY P2Pool node runs on this server with `--data-api /var/lib/vey-p2pool/api` (the
monitor reads its `pool/stats` file; `file://` paths work for any pool whose stats are local files).

Each run after a config change picks it up; nothing needs restarting.

## Files

| Path | What |
|---|---|
| `/opt/vey-hashrate/vey_hashrate.py` | the monitor |
| `/etc/vey-hashrate/config.json` | settings and pool list (kept on update) |
| `/etc/vey-hashrate/telegram.json` | Telegram secret, root only (kept on update) |
| `/var/lib/vey-hashrate/state.json` | recent block hashes, alert state, 48-hour history |
| `/var/log/vey-hashrate/alerts.log` | alert log |
| `/etc/systemd/system/vey-hashrate.{service,timer}` | the timer (every 5 minutes) |
| `<website>/hashrate.json`, `<website>/hashrate.html` | data and page |

The service runs as the owner of the website folder, can write only to the website folder
and its own state and log folders, and touches no other service.

## Install, check, remove

    sudo sh install.sh --check     # shows what would change; changes nothing
    sudo sh install.sh             # installs, adds the page and nav links, runs once
    sudo sh uninstall.sh           # removes the timer and program (page stays)

The page installer backs up every page it changes as `<page>.before-hashrate-page` and
prints the undo commands.
