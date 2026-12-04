# CANDIDATE — FCMP++ NOT ACTIVE ON MAINNET; heights set at testnet sign-off; do not announce.

# Release-check verification steps

Run these from the unpacked package directory only after the outer archive has matched the SHA-256
received through the separately authenticated channel required by `OPERATOR-GUIDE.md` §2. The
package-local checksum is a post-authentication corruption check, not a publisher identity check.
These commands are read-only: no live node, data directory or network is used.

```
sha256sum --check --strict SHA256SUMS
./bin/veylorahd --version
python3 tools/release-check.py --bin bin          # add --rpc-port/--p2p-port if 58281/58280 are taken
```

`release-check.py` runs two steps, then prints `RESULT: PASS` only if every line passes.

**1. Production identity gate.** It runs `bin/veylorah_release_check --production <genesis_hash> <manifest_sha256> <network_id> <4 funding addresses> <2 seed nodes>`, taking the values from `tools/launch-manifest.json`, a copy of the frozen `mainnet/launch-manifest.json` (its sha256 is in `SOURCE-HASH.txt`). Expected output:
```
Genesis: a1046e796bf5dc06dbc64ec4b22f93808bceca1666a6df30ad033b367ae7ad9f
Genesis allocation: 0 atomic units, 0 outputs
Miner privacy activation height (mainnet): 10000
Miner privacy activation height (testnet): 2000
FCMP++ v17/v18 heights (mainnet): 400000000 / 400000720  (PLACEHOLDER, not activated)
FCMP++ v17/v18 heights (testnet): 2100 / 2120
PASS: PRODUCTION identity and funding verification
```
The genesis, funding and miner-privacy lines are the same as those of the H = 10000 release. The `PLACEHOLDER` line means FCMP++ cannot activate on mainnet.

**2. Offline mainnet start.** It uses a throw-away directory under `/tmp`, `--offline`, and 127.0.0.1 only. Expected:
- `nettype mainnet`, height 1, block 0 hash `a1046e79…ad9f`;
- `hard_fork_info`: current version below 17, v17 earliest height 400000000, v18 earliest height 400000720 (no v17 reachable);
- a second start with `--fixed-difficulty 1` is refused (non-zero exit).

From a source checkout, the same identity gate also re-derives the configuration from the launch inputs: `python3 mainnet/verify-release.py --binary <bin>/veylorah_release_check`, which must end with `Production source, manifest and compiled identity agree.`
