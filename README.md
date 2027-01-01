# Website: mining setup guide and XMRig configs

`make-mining-guide.py` adds to the Veylorah website:

- `/mining-guide.html`: mining setup for Windows, macOS (Apple chip and Intel) and Linux:
  VEY Wallet one-click mining (solo and pool, thread choice), XMRig download from the
  official releases with checksum checks, Windows Defender exclusion, large pages,
  RandomX v2 fast-mode note, pool (vey.rellik.dev), P2Pool (marked coming soon), solo on
  your own node, choosing threads, and checking hashrate and found blocks;
- `/downloads/mining/{windows,macos,linux}/config-pool.json`, `config-p2pool.json`,
  `config-solo-local.json`, plus `README.txt` and `SHA256SUMS`. Every config uses the
  placeholder `YOUR_VEY_ADDRESS`;
- a "Mining setup" link in the main nav of every page that shares the index.html nav.

It prints its own SHA-256 first. Pages it changes are backed up as
`<page>.before-mining-guide`, and it prints the undo commands.

    sudo python3 make-mining-guide.py --check   # changes nothing
    sudo python3 make-mining-guide.py

When the VEY P2Pool is live, change its card on the page from "coming soon".
