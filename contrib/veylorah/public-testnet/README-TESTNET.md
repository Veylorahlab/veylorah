# Veylorah PUBLIC FCMP++ TESTNET

Disposable test coins only. This network is completely separate from Veylorah
mainnet: own network id, own genesis, testnet address prefix (addresses start
with `M`), testnet ports. The binaries in this package **refuse to run on
mainnet**.

## Schedule (block heights from this testnet's genesis)

| Height | Rule |
|---|---|
| 16 | development funding starts (4 public test destinations) |
| 60 | miner-privacy coinbase layout (v16 range, same rule as the mainnet privacy upgrade) |
| 120 | hard fork v17: FCMP++/Carrot (Carrot coinbase, Option A funding, FCMP++ transactions allowed; ring transactions may not use outputs created at or after 120) |
| 140 | hard fork v18: FCMP++ only |

Mainnet's schedule is unchanged by this package (mainnet v17 is still a far-future placeholder).

## Endpoints

| What | Value |
|---|---|
| Seed node (P2P) | `85.190.118.82:48080` (compiled in; also pass `--add-peer 85.190.118.82:48080`) |
| Restricted public RPC | `http://85.190.118.82:48089` only if the operator enabled it (`deploy.sh --public-rpc`) |
| Tor (onion) inbound | `vtctfkmoy2vdoafz4j7zqhwuli55aycz55xeyvj7n6heq4xlz54dyyad.onion:48085`, only while the seed runs with `--onion` (see "Using Tor") |
| Genesis hash | `23b3d324b6e2f23541d3d6af0686acfaff7bb44ac98442d5f8ccd17952746ebc` |
| Network id | `7b0d4bc9-73e5-409a-98ac-4517fc3b1701` |

## Join (any Linux x86_64 with glibc >= the version in `REQUIRES-GLIBC`)

```
unzip veylorah-fcmp-public-testnet.zip && cd veylorah-fcmp-public-testnet
sha256sum SHA256SUMS                          # must equal the value published with the release
sha256sum -c SHA256SUMS                       # every line must say OK
./bin/veylorahd --testnet --add-peer 85.190.118.82:48080 --data-dir ~/.veylorah-fcmp-testnet
# in a second terminal:
./bin/veylorah-wallet-cli --testnet --daemon-address 127.0.0.1:48081 --generate-new-wallet ~/fcmp-test-wallet
#   address               -> your receive address (starts with M); ask the operator for faucet coins
#   refresh / balance     -> after 10 blocks the coins are unlocked
#   transfer <address> 1  -> sends 1 test coin with an FCMP++ transaction (after height 140)
```

Note for the first node of a network: a node only starts `--start-mining` (and only accepts RPC commands such as `start_mining`) after it has synchronised with at least one peer. A seed node with no peers yet will not mine; connect any second node to it (it may run on the same host with `--add-exclusive-node 127.0.0.1:48080 --allow-local-ip` and its own ports) and mining starts.

Mining for testing: `./bin/veylorahd --testnet ... --start-mining <your M address> --mining-threads 1`
(RandomX v2 from v17). External XMRig 6.26.0: **fast mode only**, because its light mode computes wrong `rx/2` hashes. A patched XMRig fixes light mode; see `xmrig/XMRIG-LIGHT-MODE.md`.

Wallet note (two payments): a wallet never spends pre-v17 and Carrot outputs in the same transaction. If neither group alone can pay, the payment goes out as two transactions to the same destination; `transfer` in the CLI asks once and shows both parts and the total fee. Over RPC use `transfer_split`.

## Operator: deploy on the seed VPS (from Windows PowerShell)

```
scp veylorah-fcmp-public-testnet.zip administrator@85.190.118.82:~/
ssh administrator@85.190.118.82 "unzip -oq veylorah-fcmp-public-testnet.zip && cd veylorah-fcmp-public-testnet && sudo bash deploy-testnet.sh --dry-run"
ssh administrator@85.190.118.82 "cd veylorah-fcmp-public-testnet && sudo bash deploy-testnet.sh --package-sums-sha256 <value published with the release> --miner-address <testnet M... address> --apply-firewall"
ssh administrator@85.190.118.82 "bash veylorah-fcmp-public-testnet/check-testnet.sh"
```

An install needs `--package-sums-sha256`: the SHA-256 of the package's `SHA256SUMS` file as published with the release, outside the package (`make-package.sh` prints it). The list inside a package cannot vouch for that package, so compare the downloaded archive with the published value before unpacking it. The miner address must be a plain 95-character testnet address.

`deploy-testnet.sh` ends with `RESULT: PASS` or `RESULT: FAIL` and a list of every check. Every install step is checked. Before anything is installed, the binary is probed with `--version` only, as user `nobody`, with a 20 s timeout; on failure the script prints the host CPU model and flags.

**Timing condition (review D-2):** deploy either at least 24 h before the mainnet H=10000 miner-privacy binaries go in, or at least 24 h after block 10000 has been crossed and verified. Do not deploy in between.
- **Changes only testnet items:** user `veytest`, `/opt/veylorah-testnet`, `/var/lib/veylorah-testnet` and the unit `veylorah-testnet.service`. The unit has CPUQuota=200%, MemoryMax=3G, Nice=10 and IOWeight=50.
- **Ports:** 48080/tcp public P2P; RPC on 127.0.0.1:48081; optional restricted RPC 48089 (`--public-rpc`). The faucet wallet RPC uses 127.0.0.1:48083.
- **Refuses to run** if any of these collide with existing paths, ports or units. It never uses 58080/58081/58082 (mainnet), 58180/58181 (replay node) or 80/443 (Docker).
- **Proves nothing else changed:** it records `veylorah-node.service`'s MainPID and the Docker container list before installing, and checks both afterwards.
- **Never restarts or reloads another unit.** A new unit file is started directly; `daemon-reload` is used only with `--reinstall`, and it restarts nothing.

`check-testnet.sh` is read-only. It reports unit state, limits, height, sync, peers, hard-fork version, port bindings, and confirms that the mainnet unit is still active.

## Faucet (operator only)

```
sudo bash /opt/veylorah-testnet/current/faucet-setup.sh     # creates the faucet wallet; password in a 0600 file owned by veytest
# start the faucet wallet RPC exactly as printed (127.0.0.1:48083; it writes a random digest login to a 0600 file)
sudo -u veytest python3 /opt/veylorah-testnet/current/faucet.py send <tester address> 2   # max 10, logged
```

No password or RPC login ever appears on a command line, and the faucet RPC is reachable only from 127.0.0.1 with that login. To mine to the faucet, redeploy with `--reinstall --miner-address $(sudo cat /var/lib/veylorah-testnet/faucet.address)`.

## Uninstall / rollback

`sudo bash /opt/veylorah-testnet/current/uninstall-testnet.sh [--dry-run] [--keep-data]` removes:
- the testnet unit;
- `/opt/veylorah-testnet`;
- `/var/lib/veylorah-testnet` (kept with `--keep-data`);
- the `veytest` user;
- the testnet ufw rules.

It acts only on items carrying the testnet marker, and it checks that `veylorah-node.service` is untouched.

## External verification

Run this from any other machine (Linux x86_64, glibc ≥ the version in `REQUIRES-GLIBC`):

```
./verify-external.sh 85.190.118.82:48080
```

The script:
1. checks the package;
2. syncs a fresh node from genesis using only the seed;
3. creates two wallets and prints the first wallet's address;
4. waits for the operator to fund that address from the faucet;
5. sends an FCMP++ transfer to the second wallet and prints `RESULT: PASS` when the coins arrive.

## Using Tor

With `--onion`, the seed node also accepts connections over Tor and sends its own transactions, including faucet payments, over Tor only. A node does not mine a transaction it is holding for Tor relay until it has passed it on, so the seed needs at least one other node reachable over Tor:

```
sudo bash deploy-testnet.sh --reinstall --package-sums-sha256 <value> --miner-address <M... address> \
  --onion <seed>.onion --onion-peer <other node>.onion:<port>
```

`deploy-testnet.sh` refuses `--onion` without `--onion-peer`. Without a Tor peer, faucet payments stay in the pool and are never mined; `check-testnet.sh` reports any transaction waiting in the pool for more than 30 minutes. Until a second Tor node exists, run the seed without `--onion`.
