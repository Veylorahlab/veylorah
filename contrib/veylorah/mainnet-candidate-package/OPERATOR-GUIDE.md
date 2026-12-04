# CANDIDATE — FCMP++ NOT ACTIVE ON MAINNET; heights set at testnet sign-off; do not announce.

# Operator guide: Veylorah FCMP++ mainnet candidate (replay only)

> **This is not a release.** On mainnet these binaries follow exactly the rules of the current
> H = 10000 miner-privacy release: the same genesis, the six-year funding allocations, and the
> miner-privacy upgrade at block 10000. FCMP++/Carrot (v17/v18) sits at the unreachable placeholder
> heights 400000000 / 400000720 (`mainnet_activation_set = false`). It cannot activate.
> The real v17/v18 heights are set in a **new** build at testnet sign-off (~Mon 7 Dec 2026; target v17 ≈ 18300,
> ~Thu 10 Dec 2026 ~14:00 UTC; v18 = v17 + 720). Do not announce this package. Do not give it to pools,
> miners or exchanges.

Its only purpose now: run the **mainnet replay** on the owner's server **after block 10000**. The replay
proves that this candidate reproduces the live chain block for block, and the issuance from
genesis, under the H = 10000 rules.

## 0. Gates and abort rule (project team)

Keep the candidate in "replay only" status until all of these hold:
- The outer candidate archive matches the SHA-256 value received through a separately authenticated
  channel, before the archive is extracted or any package-local file is trusted (§2).
- `tools/release-check.py --bin bin` prints `RESULT: PASS`. This covers the production identity, the funding and H = 10000 checks, the placeholder v17/v18, and the offline mainnet start (§6).
- The mainnet replay (§5), run **after block 10000**, prints `IDENTICAL` and `ISSUANCE MODEL MATCHES FROM GENESIS` up to the live tip.
- The live node stays on the H = 10000 release during the replay. Its service, unit file and data are never touched.
- **Abort rule:** if the replay prints `DIFFERENT`, or the issuance does not match, or the candidate stalls, stop the candidate (§7) and report it. Never point the live service at a candidate that has not passed the replay.
- The candidate replay node must never peer with the live node in a way that lets the live node ban 127.0.0.1. The replay script uses exclusive peers, binds 127.0.0.1:58180/58181, and runs no ZMQ and no IGD.

## 1. What you must do

Nothing on the live node. Every node operator, pool and miner keeps running the **H = 10000 release**.
The owner runs only the replay, once mainnet is past block 10000.

## 2. Authenticate the archive before extraction

The project team must send both the expected archive SHA-256 and these pre-extraction instructions
through a separately authenticated channel whose identity does not depend on the artifact host or
transfer. If that independently delivered value is unavailable, stop. Do not use a digest from the
download location, the archive, or an adjacent `.sha256` file as the trust anchor.

Run only system tools until the outer archive has matched the independently delivered digest. Set
`ARCHIVE` to the unopened artifact's exact filename and paste the 64 lowercase hexadecimal digits
from the authenticated channel:

```
ARCHIVE=./veylorah-fcmp-candidate.tar.gz
EXPECTED_ARCHIVE_SHA256='paste the authenticated 64-digit archive SHA-256 here'

printf '%s\n' "$EXPECTED_ARCHIVE_SHA256" | grep -Eq '^[0-9a-f]{64}$' \
  && printf '%s  %s\n' "$EXPECTED_ARCHIVE_SHA256" "$ARCHIVE" | sha256sum --check --strict - \
  || echo "ARCHIVE NOT AUTHENTICATED: do not extract it"
# The check above must print: <archive>: OK   and must not print ARCHIVE NOT AUTHENTICATED
```

Stop on any error or mismatch. Only after the outer check prints `OK` may you extract the archive,
enter its single candidate directory, and perform the package's post-authentication corruption and
release checks. Extract into a new directory so stale or unlisted files cannot be imported or run:

```
EXTRACT_ROOT=./authenticated-candidate
mkdir -- "$EXTRACT_ROOT" \
  && tar --extract --gzip --file "$ARCHIVE" --directory "$EXTRACT_ROOT" \
  && cd "$EXTRACT_ROOT"/veylorah-fcmp-*/ \
  && sha256sum --check --strict SHA256SUMS      # mkdir must succeed (new directory); every line must say OK
./bin/veylorahd --version                # Veylorah 'Mainnet Candidate' (v0.19.0.0-beta.3.1-<commit>)
cat SOURCE-HASH.txt                      # commit, trees, launch-manifest hash
cat FROZEN-FCMP.md BUILD-INFO.txt        # frozen components; toolchain; AVX-512 scan (0 in every executable)
python3 tools/release-check.py --bin bin
#   must end with: RESULT: PASS   (see RELEASE-CHECK.md for every line it checks)
```

`SHA256SUMS` checks extraction and storage integrity after the outer archive has been authenticated;
it does not authenticate the publisher by itself.

Requirements:
- Linux x86_64 with glibc of at least the version in `REQUIRES-GLIBC`.
- OpenSSL 3 from the system (`libssl3` / `libssl3t64`).
- `ldd libexec/veylorahd | grep "not found"` must print nothing when run with `LD_LIBRARY_PATH=lib`. The `bin/` wrappers set that path.

## 3. Install side by side (do not touch the running service)

```
sudo install -d /opt/veylorah-fcmp-candidate
sudo cp -a bin libexec lib tools SHA256SUMS SOURCE-HASH.txt FROZEN-FCMP.md BUILD-INFO.txt REQUIRES-GLIBC /opt/veylorah-fcmp-candidate/
/opt/veylorah-fcmp-candidate/bin/veylorahd --version
```

Leave the live node, its unit file (`veylorah-node.service` or your name), its binary
directory and its data untouched. The candidate never uses the live data directory.

## 4. Back up first

The replay never writes to the live data. Back up anyway before the first run:
```
sudo systemctl stop veylorah-node            # your unit name; stop wallet-rpc too
sudo tar -C <parent of data dir> -czf /root/veylorah-data-$(date +%F).tgz <data dir name>
sudo systemctl start veylorah-node
tar -czf ~/veylorah-wallets-$(date +%F).tgz <wallet directory>        # every *.keys file and cache
```

**Database format:** the candidate migrates an LMDB database from v5 to v6 **one way**. Only ever give the candidate a new, empty data directory. The replay script refuses any directory that holds a chain it did not create.

## 5. Run the replay (after block 10000)

The reference node is the live node running the H = 10000 release. The script reads its RPC only.
```
/opt/veylorah-fcmp-candidate/tools/replay-mainnet.sh \
   --bin /opt/veylorah-fcmp-candidate/bin \
   --ref-rpc 127.0.0.1:58081 \
   --data-dir /var/lib/veylorah-fcmp-replay \
   --peer 85.190.118.134:58080 --peer 85.190.118.82:58080 \
   --issuance-ref
#   PASS requires: IDENTICAL for [0, tip) and ISSUANCE MODEL MATCHES FROM GENESIS (candidate and reference)
```
Offline alternative: export with the live v0.18 tools and import with verification
(`--import chain.raw`; the options are listed at the top of `tools/replay-mainnet.sh`).

### systemd override (optional, for a long replay that must survive a logout)

Run the candidate as its **own** transient unit, never as an override of the live unit:
```
sudo systemd-run --unit=veylorah-fcmp-replay --property=Nice=10 --property=CPUQuota=150% \
   --property=MemoryMax=4G --property=DynamicUser=yes --property=StateDirectory=veylorah-fcmp-replay \
   --property=NoNewPrivileges=yes /opt/veylorah-fcmp-candidate/tools/replay-mainnet.sh \
   --bin /opt/veylorah-fcmp-candidate/bin --ref-rpc 127.0.0.1:58081 \
   --data-dir /var/lib/veylorah-fcmp-replay --peer 85.190.118.134:58080 --issuance-ref
journalctl -u veylorah-fcmp-replay -f
```
A drop-in on the live unit (`systemctl edit veylorah-node`, `ExecStart=` pointing to
`/opt/veylorah-fcmp-candidate/bin/veylorahd`) is **not** part of this candidate. It belongs to the
later release with the real heights, and only after the owner's decision. Do not create it now.

## 6. Verify (what "behaves exactly like the H = 10000 release" means)

`tools/release-check.py --bin bin` checks, and prints each line:
- `veylorah_release_check --production <frozen launch manifest>` → `PASS: PRODUCTION identity and funding verification`; genesis `a1046e79…ad9f`; miner-privacy height (mainnet) 10000; v17/v18 `400000000 / 400000720 (PLACEHOLDER, not activated)`.
- An offline mainnet start in a throw-away directory, on 127.0.0.1 ports 58281/58280, shows `nettype mainnet`, height 1 and genesis `a1046e79…ad9f`. `hard_fork_info` reports a current version below 17 and v17/v18 earliest heights 400000000 / 400000720, so no v17 is reachable.
- `--fixed-difficulty` is refused on mainnet.

The replay (§5) is the chain-level proof.

## 7. If something goes wrong (recovery)

- Stop the candidate: `Ctrl-C` in the replay terminal, or `sudo systemctl stop veylorah-fcmp-replay`, or `pkill -f /opt/veylorah-fcmp-candidate/libexec/veylorahd`.
- The live node is not affected. Check it: `curl -s 127.0.0.1:58081/json_rpc -d '{"jsonrpc":"2.0","id":"0","method":"get_info"}' | grep -E '"height"|"status"'`.
- Delete the replay data directory (`/var/lib/veylorah-fcmp-replay`) before a fresh run.
- If the live node logs `Host 127.0.0.1 blocked`, a local node peered with it outside the replay script. Stop that node, then `unban 127.0.0.1` in the live daemon console, or restart the live node (bans are kept in memory only).

## 8. When can you go back? (revert rule)

- Nothing to revert on the live node: this candidate never replaces it.
- **Never point the live node at a data directory the candidate has opened.** The LMDB v5 → v6 migration is one-way, and the H = 10000 release cannot open a v6 database. If that happens by mistake, restore the §4 backup.
- **Wallets: one-way too.** A wallet opened and saved by this package's `veylorah-wallet-cli` / `veylorah-wallet-rpc` writes a cache that the H = 10000 wallet cannot load (tested: `failed to load wallet`). The `.keys` file still opens. Keep using the H = 10000 wallets on mainnet. If an old wallet refuses a cache, copy the wallet away, delete only the cache file (the one without `.keys`), open the `.keys` file with the H = 10000 wallet and rescan.
- After a later release with real heights goes live and the chain passes v17, going back to the H = 10000 release is **not** possible without leaving the network. That rule belongs to that release's guide.

## 9. Compatibility

| Component | Status |
|---|---|
| Live node (H = 10000 release) | Stays as it is. Reference for the replay (read-only RPC). |
| veylorahd (this package) | Mainnet: H = 10000 rules, v17/v18 unreachable. Local replay tests: identical to the v0.18 + privacy reference on testnet chains (FCMP-REPORT §10–§11). Live-mainnet replay: **to be run by the owner** (§5). |
| veylorah-wallet-cli / wallet-rpc (this package) | Opens v0.18 wallet files (tested on the testnet). A cache it saves cannot be read by the H = 10000 wallet (§8). Not for mainnet use while this is a candidate. |
| Pools, miners, explorers, exchanges | **Not affected; do not distribute this package to them.** |
| Hardware wallets | Not supported by this code. |

Veylorah core team — internal engineering. This guide and the tests behind it are internal engineering work, not an independent audit.
