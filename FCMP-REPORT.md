# Veylorah FCMP++ branch: validation report

Branch: `privacy-merge` in `/build/veylorah`. The final commit is given in the closing section and in `git log`.

Scope: FCMP++/Carrot only. The one point of contact with the miner-privacy upgrade is the compatibility rule for heights H ≤ h < v17.

All tests ran on private networks bound to 127.0.0.1. No public network was contacted.

Every failed or unexecuted item is classified as one of:
- **product defect**
- **harness failure**
- **expected refusal**
- **blocked**

**Summary.**
- The branch builds. It enforces the miner-privacy rule byte-identically to the v0.18 privacy patch for [H, v17), and Option A from v17.
- It passed every executed functional, negative and upstream FCMP++/Carrot test. No product defect was found.
- **It is not ready for mainnet.** The blockers are in section 2.
- A public-testnet package is ready for the owner's VPS: `/build/release/veylorah-fcmp-public-testnet.zip`.

---

## 1. Miner-privacy compatibility (privacy-merge task)

### Code
- `src/cryptonote_core/veylorah_miner_privacy.h` is byte-identical to the privacy patch (sha256 `b1e279cd…`).
- The construction and validation in `cryptonote_tx_utils.cpp` are the same as the patch, placed in the legacy (pre-Carrot) path.
- **Ordering.** `static_assert(H < v17)` holds on mainnet and testnet (`cryptonote_tx_utils.cpp`).
- **Testnet release schedule.** H = 2000 (privacy default), v17 = 2100, v18 = 2120.
- **QA builds** can lower the testnet heights at compile time only. `release_check` prints all heights and refuses production approval for any testnet override.
- **Mainnet:** privacy H = **10000** (owner decision, commit `b36d7ad`; the header is still byte-identical to the privacy patch `proposed-h10000.patch`). v17 = 400000000 placeholder.

### Test run
- Build: QA build with H = 100, v17 = 300, v18 = 320, matching the privacy-patch QA build (`/tmp/privfix/core-qa/build/qa-testnet-h100`).
- Evidence: `contrib/veylorah/testnet-privacy/evidence/`.

| Check | Result |
|---|---|
| Template byte identity, pre-H (h = 60). Timestamp, nonce and the fork-vote byte normalised. | Identical, 296 bytes (`reverse.txt`) |
| Template byte identity, [H, v17) (h = 160 and h = 290). The random D and the vout[0] derived from it are substituted. | Identical, 461 bytes; coinbase byte-identical (`reverse.txt`, `crosscheck.txt`) |
| Branch → privacy patch: blocks 1..289 accepted | Hashes identical, `get_coinbase_tx_sum` equal (`crosscheck.txt`) |
| Privacy patch → branch: blocks 1..159, including a privacy-patch wallet transfer, accepted | Hashes identical, sums equal (`reverse.txt`) |
| New layout at h = 60 < H | Rejected by **both** builds |
| Range [H, v17) negatives: old layout, D = R, funding slot ≠ R, D = identity, 4 additional keys, fund amount moved | All rejected ("Invalid Veylorah six-year funding allocation"); honest control accepted (`negative.txt`) |
| (a) Chain crossed H, v17, v18 to height 406 | OK |
| (b) All pre-fork outputs found after hard rescan and spent after v18 | A 310/310, B 7/7, C 7/7, fund0..3 274/274 each (`rescan.txt`, `run_confirm.log`) |
| Miner rewards from [H, v17) found and spent after v18 | 201/201 (heights 100–299); funding outputs from 100–299: 200/200 per wallet (`privrange.txt`) |
| (c) Emission | Model = daemon = 14244181866656285 atomic units; 0 mismatches; pre-fork sum and hashes unchanged (`emission.txt`) |
| (d) Funding audit | 284 legacy-valid, 106 Carrot-valid, 0 failures |
| (d) Linkability | Blocks 50 and 99 linkable; 100, 101, 250 and 299 not (privacy layout); 300 and 330 not (Carrot) (`linkability.txt`) |
| (e) Post-v17 negatives (amount, destination, anchor, ephemeral key, extra output) | All rejected; control accepted |

**Normalised field.** The block `minor_version` is the hard-fork vote: 18 in this branch and 16 in the v0.18 build. It is outside the coinbase, and both builds accept each other's blocks.

**Interruptions.** The sweep phase was interrupted by machine restarts. It was resumed from persisted node and wallet data, and the evidence logs show the resumption.

---

## 2. Completeness audit (branch vs upstream beta 3.1)

### Fixed in this branch
| Item | Location | Action |
|---|---|---|
| Upstream mock mainnet v17/v18 rows and upstream Monero testnet heights | `src/hardforks/hardforks.cpp` | Replaced by the Veylorah tables |
| Stressnet beta-2.x rollback hack (keyed on height 3012000) | `src/cryptonote_core/blockchain.cpp:457` | Disabled |
| Block-template reserved offset with no main tx pubkey | `src/rpc/core_rpc_server.cpp` (`get_block_template`) | Fixed; `miner_output_index` added |
| Light-wallet reference in the ported legacy-output policy | `src/wallet/wallet2.cpp` | Adapted |

### Blockers (cannot be fixed in scope)
| # | Item | Location | Class | Exact action needed |
|---|---|---|---|---|
| B1 | Mainnet v17/v18 heights and times are placeholders | `src/veylorah_upgrade_heights.h:23-26` | blocked (owner) | Owner sets heights and sets `mainnet_activation_set = true`, published in a signed upgrade manifest |
| B2 | `CRYPTONOTE_BLOCK_GRANTED_FULL_REWARD_ZONE_V17 = 10000000`, marked "STRESSNET SPECIFIC" | `src/cryptonote_config.h:61` | blocked (upstream) | Adopt Monero's final v0.19 value. A static_assert in `hardforks.cpp` blocks mainnet activation until it changes |
| B3 | Beta consensus formats (FCMP++ proof, Carrot, block header fields, RandomX v2 commitment) may change before Monero's final release | beta tree | blocked (upstream) | Rebase onto the final v0.19 tag, then rerun this report's suites |
| B4 | FCMP++/Carrot multisig unimplemented ("FCMP++/Carrot multisig unimplemented // TODO: Carrot") | `src/wallet/wallet2.cpp:8727, 14863` | blocked (upstream / separate workstream) | Separate multisig branch (owner decision: three-message flow) |
| B5 | Hardware wallets refused: "hardware device not supported" | `src/wallet/wallet2.cpp:5733` | blocked (upstream) | Wait for device support in upstream Monero, then test |
| B6 | `import_blockchain` not implemented for FCMP++ | `src/wallet/wallet2.cpp:14621` | unsupported path | Wallets must sync from a daemon. Document it |
| B7 | Unlock-time display "FIXME: update for FCMP++" | `src/wallet/wallet2.cpp:7474`, `src/wallet/wallet_rpc_server.cpp:188` | upstream, cosmetic | Wait for upstream. Non-zero unlock times are rejected for new transactions from v17 |
| B8 | Wallet tree-cache reorg-depth FIXMEs | `src/wallet/wallet2.cpp:14617, 15223` | upstream | Wallets may need a rescan after reorgs deeper than the max reorg depth. The 80-block daemon reorg test passed (section 3) |
| B9 | `DEFAULT_FEE_ATOMIC_XMR_PER_KB = 500 // Just a placeholder!` | `src/cryptonote_config.h:257` | no effect | Unreferenced anywhere in `src/`. No action |
| B10 | Shortened long-term weight window on TESTNET from v17 (stressnet) | `src/cryptonote_config.h:63`, `blockchain.cpp` (`update_next_cumulative_weight_limit`) | testnet only | Mainnet is unaffected. Remove when upstream does |
| B11 | Release identity: version `0.19.0.0-beta.3.1`, release name "Mainnet Candidate" | `src/version.cpp.in` | owner | Choose the release version and name |
| B12 | No upgrade manifest, and no frozen Option A known-answer vectors in `verify-release.py` / `release_check` | `mainnet/` | open | Add vectors at H17−1, H17, funding_end−1 and funding_end, plus a second implementation |
| B13 | Upstream `TODO` markers in fcmp_pp, carrot_core, carrot_impl, cryptonote_core, wallet tx_builder, scanning and DB code | 94 markers | upstream | List them with `grep -rn TODO src/fcmp_pp src/carrot_* src/cryptonote_core src/wallet/{tx_builder,scanning_tools,hot_cold}.cpp src/blockchain_db/lmdb/db_lmdb.cpp`; track upstream |

No disabled verification was found in the consensus path. Fast-sync block hashes, upstream checkpoints, DNS checkpoints and update checks are disabled by design, as on the live network.

---

## 3. Validation suite on the final (public-testnet) build

Schedule: H = 60, v17 = 120, v18 = 140. Evidence: `contrib/veylorah/testnet-final/evidence/`.

| Test | Result | Class |
|---|---|---|
| Mining (built-in miner plus template RPC) through v1..v18 | OK to height 260 | — |
| Daemon restart at 40, 59, 60, 61, 100, 119, 120, 121, 139, 140, 141 (before, at and after H, v17 and v18) | All 11: same top hash after restart, next block accepted (`restart.txt`) | One **harness failure** at 139 (pid-file race in the stop helper). Fixed, series resumed |
| Ring transfer before v17 | OK (2-in) | — |
| FCMP++ 1-in/2-out transfer | OK, rct_type 7, weight 7650 | — |
| FCMP++ sweeps with 1, 2, 8 and 16 inputs | All accepted | — |
| Multi-input sweeps (4–128 inputs per tx, 17 txs) | All confirmed (privacy run, section 1) | — |
| Wallet scan and full hard rescan | OK (sections 1 and 3) | — |
| Two-node P2P sync of a fresh node from genesis (loopback, exclusive peers) | 260 blocks in **11.6 s**; 0 hash mismatches; equal emission; no non-loopback connection on testnet ports (`p2p.txt`) | — |
| Reorg across v17 and v18: node3's own branch 100..179 vs node1's chain to 260 | `REORGANIZE SUCCESS! on height: 100`; node3 ends on node1's tip (`reorg.txt`) | — |
| Invalid FCMP++ proof (one byte flipped) | Rejected: "Failed to verify input FCMP++ signatures" | expected refusal |
| Amount conservation: fee +1 | Rejected: "simple-style batch verification failed" | expected refusal |
| Amount conservation: output commitment +1 | Rejected: same message | expected refusal |
| Forged key image | Rejected, but by "unsorted inputs" before the proof check | expected refusal (by an earlier rule) |
| Malformed tx (truncated) | Rejected: "Sanity check failed" | expected refusal |
| Double spend in mempool (same key images) | Second tx rejected, `double_spend=true` | expected refusal |
| Double spend across blocks (after tx1 mined) | tx2 rejected, `double_spend=true`. tx1 resubmitted returns OK "Not relayed" as an already-known tx; pool stays empty | expected refusal |
| Fee-too-low as an isolated rule | Not executed: changing the fee breaks the balance proof first, so the fee rule cannot be isolated | **blocked** (harness needs a custom tx builder) |
| Weight or size limit violation | Not executed: the wallet caps txs at 128 inputs and 16 outputs | **blocked** (same reason) |
| Spending legacy outputs after v18 (coinbase, funding, ordinary, pre-RingCT) | All spent: 18 pre-RCT, 59 coinbases locked at the fork, 274 funding outputs per wallet, ordinary outputs | — |

### Upstream test suites
| Suite | Result | Class |
|---|---|---|
| Upstream unit tests, FCMP++ subset (`unit_tests_fcmp`: carrot_convergence, carrot_core, carrot_fcmp, carrot_impl, carrot_legacy, carrot_transcript_fixed, carrot_tx_builder, curve_trees, fcmp_pp, tree_cache) | **152 run: 151 passed, 0 failed, 1 skipped** (`fcmp_pp.force_init_gen_u_v`, skipped upstream). Time 1105 s (`unit_tests_fcmp.txt`) | — |
| monero-oxide at pinned rev 31c26d96: `cargo test --release` for helioselene, ec-divisors, generalized-bulletproofs, full-chain-membership-proofs, monero-fcmp-plus-plus, generators, monero-ed25519 | **37 passed, 0 failed** across 19 test binaries (exit 0). The full-chain-membership-proofs suite (6 tests, including malleated-proof rejection and multi-input proofs) took 2912 s (`rust_cargo_tests.txt`) | — |
| Full upstream `unit_tests` binary and core_tests | Not built | **blocked** (memory/time on this 2-CPU, 8 GB workspace; three OOM kills during builds, `build-notes.txt`) |
| Upstream functional tests (`functional_tests_rpc.py`) | Not run | **expected refusal**: they need regtest (FAKECHAIN), which the Veylorah daemon refuses by design |
| `fcmp_pp_rust` crate's own tests | None exist in the crate | — |

---

## 4. Versions

From `versions.txt`:

| Item | Value |
|---|---|
| Upstream | Monero `v0.19.0.0-beta.3.1`, commit `d80596ad18110390b6ca97a77e29aba36f4644c9` |
| monero-oxide | rev `31c26d96eaadbba910ffe3613ad8b4cf9c598a93` |
| crypto-bigint | patched to `kayabaNerve/crypto-bigint`, branch `c-repr` |
| Cargo.lock | sha256 `6a8e9217b94169e26a8f595cb528d72c19dc2f5484e903c57328c594d62f8239` |
| Toolchain | rustc/cargo 1.97.0; gcc 13.3.0; cmake 3.28.3; boost 1.83 |
| Submodules | gtest 52eb810, mx25519 420ccc2, randomx aaafe71, rapidjson 24b5e7a, supercop e887b2f |

## 5. Performance

Machine: 2 vCPU Intel Xeon @ 2.30 GHz, 8 GB RAM, Linux 6.18. Shared with other jobs, so the timings are upper bounds.

| Inputs | Tx size | Weight | Wallet build + prove | Daemon verify (`send_raw_transaction`, full) | Wallet peak RSS |
|---|---|---|---|---|---|
| 1 | 5593 B | 7650 | 0.86 s | 0.035 s | 97 MB |
| 2 | 6972 B | 9093 | 1.61 s | 0.046 s | 99 MB |
| 8 | 13006 B | 17239 | 5.49 s | 0.119 s | 109 MB |
| 16 | 19558 B | 27887 | 11.13 s | 0.221 s | 128 MB |
| 128 | — | — | ~100–120 s per tx (sweeps) | — | — |

- Upstream unit test: membership proof for 81 inputs constructed in 72.8 s and verified in 1.9 s.
- Full P2P sync from genesis: 260 blocks with FCMP++ txs in 11.6 s.
- Syncing node peak RSS: 627 MB.

## 6. Compatibility

| Component | State | Evidence |
|---|---|---|
| CLI wallet | Builds. The public-testnet build refuses mainnet. Scripted flows used wallet RPC | build; probe output |
| Wallet RPC | Works: create/restore, refresh, rescan, transfer, sweep_all, do_not_relay, incoming_transfers across v16→v18 | sections 1 and 3 |
| Multisig | **Not supported on this branch** (upstream unimplemented, B4). A separate workstream is in progress | `wallet2.cpp:8727` |
| Hardware wallets | **Unsupported and untested.** The beta refuses devices (B5) | `wallet2.cpp:5733` |
| XMRig / RandomX v2 | **Untested** (no XMRig in this workspace). The daemon's built-in miner and `submit_block` of RPC templates work through v17/v18, including RandomX v2 and the commitment | runs |
| Mining pool (pool v2, `/build/pool-v2`) | **Not compatible after v17 without a change.** It reads the amount of coinbase output 0 (`pool.c:688-739, 1146`); from v17, outputs are sorted, so output 0 is often a funding output. Fix: use `miner_output_index` from `get_block_template` (implemented and tested, section 1) and the Carrot output layout. Before v17 the pool is unaffected | code reading; `rpc_template.txt` |
| GUI wallet apps | Untested. They need the Rust toolchain for every target and a new source pin | — |
| Block explorer | Untested. It must parse Carrot outputs, FCMP++ proofs and additional-pubkey coinbases | — |

## 7. Public testnet package

Files:
- `/build/release/veylorah-fcmp-public-testnet.zip`
- Sources: `contrib/veylorah/public-testnet/`

Build:
- CMake option `-D VEYLORAH_PUBLIC_FCMP_TESTNET=ON`, off by default.
- Testnet-only binaries with their own testnet network id and genesis (genesis `23b3d324…6ebc`).
- Compiled-in seed `85.190.118.82:48080`.
- Schedule: privacy H = 60, v17 = 120, v18 = 140.
- The daemon and wallets **refuse mainnet**. Mainnet constants are unchanged.

Package contents:
- Stripped binaries and wrapper scripts.
- Bundled shared libraries; requires glibc ≥ 2.38.
- `SHA256SUMS`, `SOURCE-COMMIT`, `VERSION`, `REQUIRES-GLIBC`.
- `deploy-testnet.sh`: a single `sudo bash deploy-testnet.sh` run.
  - Checks platform, glibc, CPU/RAM/disk and checksums.
  - Probes the binary on the host and requires the testnet-only build.
  - Refuses on any collision with the mainnet node (`veylorah-node.service`, `/home/administrator/veylorah-*`, ports 58080–58082), the replay node (58180/58181, `~/vey-replay`), Docker (80/443) or an existing install.
  - Creates user `veytest`, `/opt/veylorah-testnet` and `/var/lib/veylorah-testnet`, and the only unit `veylorah-testnet.service` (CPUQuota=200%, MemoryMax=3G, Nice=10, IOWeight=50, hardening).
  - P2P 48080 public; RPC 127.0.0.1:48081; restricted RPC 48089 only with `--public-rpc`; faucet wallet RPC 127.0.0.1:48083.
  - Never restarts or reloads another unit. A new unit is started directly; `daemon-reload` runs only with `--reinstall`.
  - Records the mainnet unit's MainPID and the Docker container list before installing and verifies them afterwards.
  - Prints a PASS/FAIL summary; has a `--dry-run` mode.
- `check-testnet.sh`: read-only status.
- `faucet.py`: owner-run, local wallet RPC on 48083, at most 10 coins per payout, logged.
- `verify-external.sh`: a fresh external node syncs, then completes and confirms an FCMP++ transfer.
- `README-TESTNET.md`: schedule, endpoints, PowerShell deploy commands, joining, faucet.

Target host (owner inventory): Ubuntu 26.04.1, glibc 2.43, 8 CPU, 16 GB RAM, 382 GB free.

**glibc 2.43 is not verified.** The binaries are built against glibc 2.39 and need ≥ 2.38. glibc is backward-compatible, so they are expected to run on 2.43, but they were not run on 2.43 here. Before changing anything, `deploy-testnet.sh` runs the binary on the host and refuses with FAIL if it does not start. If that happens, the fallback is a static build through the `contrib/depends` toolchain, the route that worked for the miner-privacy candidate; it was not done here because of build time and memory.

Locally verified:
- Checksums pass.
- Binaries run with an empty environment.
- Mainnet is refused by the daemon and the wallet.
- `deploy-testnet.sh --dry-run` reaches its summary.
- The generated unit passes `systemd-analyze verify`; the only warning is the binary path not yet installed.

Not verifiable here (the workspace cannot reach the VPS): the deployment on 85.190.118.82 and `verify-external.sh` against it.

## 7a. Portable rebuild and review fixes (after the owner's dry run on the VPS)

**What happened.** On 85.190.118.82 (AMD EPYC-Rome, no AVX-512), the first package stopped at the host probe with "Illegal instruction". Nothing was changed on the server, because the probe runs before any install step.

**Cause.** The binaries were built with `-march=native` on an AVX-512 build host. The superseded `veylorahd` contains 919 AVX-512 instructions.

**Fix.** The package is rebuilt with `ARCH=x86-64`:
- C/C++ use `-march=x86-64`.
- AES and AVX2 are used only where they are selected at run time: RandomX argon2 via `randomx_get_flags`, mx25519 via `MX25519_TYPE_AUTO`, and curve25519-dalek through its own AVX2 runtime check.
- The Rust library uses the default `x86-64` target CPU, with no `RUSTFLAGS` and no cargo config.
- `BUILD-INFO` in the package records these flags.

**Portability evidence** (`contrib/veylorah/testnet-portable/evidence/`):
- **qemu.** All shipped binaries run `--version` under `qemu-x86_64 -cpu` qemu64, Nehalem, Westmere and **EPYC-Rome**. `veylorahd --testnet --offline` starts and answers `get_info` under qemu64, Nehalem and EPYC-Rome. Offline wallet generation and the `release_check` crypto checks pass under qemu64 and Nehalem.
- **AVX-512 scan.** No Veylorah-built binary contains any AVX-512 instruction. Of the bundled libraries, only stock Ubuntu `libcrypto.so.3` and `libsodium.so.23` contain AVX-512 code, and only in paths chosen by CPUID at run time, so it is never executed on EPYC-Rome.
- **Regression on the portable build.**
  - Upstream FCMP++/Carrot/curve-tree unit tests: **152 run, 151 passed, 1 skipped (upstream skip), 0 failed** (`unit_tests_fcmp_portable.txt`).
  - Private-testnet smoke: crossed H=60, v17=120 and v18=140 to height 215. One FCMP++ 1-in/2-out transfer was received in full (3 coins).
  - A second node synced 226 blocks over loopback P2P in 13.8 s, with an equal tip and equal emission and no non-loopback connection (`smoke.txt`).

**Review fixes** (FCMP-FINAL-REVIEW D-1, D-3 to D-6):
- **D-1 (probe).** The host probe now runs only `--version`, as user `nobody` via `setpriv`, from a world-readable temporary copy, with `timeout 20`; a timeout counts as FAIL. The testnet-only build is recognised from a line that this build prints in `--version`, so the probe can never start a daemon.
- **D-1 (tested).** A package carrying a non-testnet daemon is refused: `deploy_wrong_binary_test.txt`.
- **D-3 (install errors).** Every install step is checked and fails with a clear FAIL line. On any failure the script prints the host CPU model and flags.
- **D-4 (RPC exposure).** The post-check now also fails if RPC 48081 is reachable on any address other than 127.0.0.1.
- **D-5 (faucet credentials).**
  - `faucet-setup.sh` creates the wallet password file (0600, owned by `veytest`).
  - The faucet wallet RPC uses `--password-file` and its own random digest login file (0600). No password or login ever appears on a command line.
  - `faucet.py` authenticates with that login file.
- **D-6 (uninstall).** `uninstall-testnet.sh` removes only items that carry the testnet marker: the unit, `/opt` and `/var/lib` trees, the `veytest` user and the testnet ufw rules. It verifies that the mainnet unit is untouched and supports `--dry-run` and `--keep-data`.
- **D-2 (timing).** Recorded in the README as an operating condition: deploy either at least 24 h before the H=10000 binaries go in, or at least 24 h after block 10000 has been crossed and verified.
- **D-7 and D-8.** Unchanged and recorded: the bundled libraries get no OS security updates, so rebuild the package periodically; the real deployment on the VPS is still unverified.

## 7b. Owner decision: frozen Veylorah FCMP++

Veylorah ships its own frozen FCMP++/Carrot implementation based on this code and does not wait for Monero's final release. The exact frozen identifiers are generated into `FROZEN-FCMP.md` in the package:
- Veylorah commit and `src/` tree object;
- Monero beta base `d80596ad…`;
- monero-oxide rev `31c26d96eaadbba910ffe3613ad8b4cf9c598a93`;
- crypto-bigint commit `78352771…`;
- Cargo.lock sha256;
- submodule pins.

Blocker B3 (upstream format churn) therefore becomes an accepted owner decision. Any later upstream change is a new Veylorah hard fork.

Blocker B2 changes: Veylorah must now choose its own `FULL_REWARD_ZONE_V17` value instead of waiting for upstream Monero's. The build guard stays in place until it is set.

## 8. Not ready for mainnet: required before activation

1. Clear blockers B1–B3 and B11–B12.
2. Obtain an independent review of Option A and the privacy rule port.
3. Upgrade the pool and explorer.
4. Run the mainnet replay procedure in `VEYLORAH-FCMP-STATUS.md` §4 on the owner's server.

## 9. Final state

- Branch `privacy-merge`; the final commit hash is in the closing reply and in `git log -1`.
- Rust (monero-oxide at the pinned rev): 37 passed, 0 failed (`contrib/veylorah/testnet-final/evidence/rust_cargo_tests.txt`).


## 10. Mainnet candidate (25 Nov 2026)

Build `build/mainnet-candidate` from commit `62662d3`. No compiled source changed after it.
- Flags: `ARCH=x86-64`, 420/420 compile commands use `-march=x86-64`, and the Rust library uses its default target.
- All 8 shipped/test binaries contain **0** AVX-512 instructions.
- Evidence: `contrib/veylorah/mainnet-candidate/evidence/`.

**Decisions open for the owner.** Mainnet stays guarded until both are made:
- `FULL_REWARD_ZONE_V17`: proposed 300000. See `docs/veylorah/DECISION-FULL-REWARD-ZONE-V17.md`.
- v17/v18 heights: proposed 37600 / 38320. See `docs/veylorah/DECISION-MAINNET-V17-V18-HEIGHTS.md`.

`veylorah_release_check --production` passes (genesis, funding, privacy H = 10000) and prints the v17/v18 placeholders.

| Test | Result |
|---|---|
| `unit_tests_fcmp` (upstream FCMP++/Carrot/curve-tree + 5 new `veylorah_v17_params`) | 157 run: 156 passed, 1 skipped (`fcmp_pp.force_init_gen_u_v`, upstream skip), 0 failed |
| Offline mainnet start | Genesis `a1046e79…ad9f`, reward 0; v17/v18 earliest heights 400000000 / 400000720; `--fixed-difficulty` refused |
| Replay harness, P2P route (v0.18 + privacy reference → candidate) | IDENTICAL [0,2060); issuance model matches on both nodes; PASS |
| Replay harness, verified-import route | IDENTICAL [0,2060); issuance matches; PASS |
| Replay harness, negative controls | In-use dir refused; DIFFERENT chain detected; foreign-chain dir and failed import refused **after two harness fixes** (`phase_a2.txt` note, `phase_a3.txt`) |
| v16 → v17 → v18 on the candidate (testnet H = 2000, v17 = 2100, v18 = 2120) | See the list below this table |

v16 → v17 → v18 results:
- v0.18 wallet files open with correct balances.
- Ring transfer in [H, v17).
- The v0.18 reference accepts candidate blocks 2060..2099 (40/40) and rejects v17 block 2100.
- Funding validation passes at 2099, 2100, 2119, 2120 and 2121.
- FCMP++ 1-in/2-out transfer: rct_type 7.
- Sweep after v18 of 9 outputs, 8 of them ring-era.
- Restart: same top block.
- Issuance model matches from genesis to 2202.
- A second node syncs from genesis: IDENTICAL.
- URI: `veylorah:` is emitted, and the legacy `monero:` is accepted. <!-- VEYLORAH-COMPAT: legacy URI scheme -->

Not run here:
- Contact with the live mainnet (by design). The owner runs `contrib/veylorah/mainnet-replay/replay-mainnet.sh` on the server.
- The full upstream `unit_tests` (memory).


## 11. Merges, two payments, owner decisions, full rename, packages (25 Nov 2026)

Owner decisions of 25 Nov 2026, now in the tree:
- mixed inputs use **two payments**;
- `FULL_REWARD_ZONE_V17` = **300000**, approved;
- the **full internal rename** is approved.
- Heights target, revised 17:20 UTC: v17 ≈ **18300**, ~Thu 10 Dec 2026 14:00 UTC, and v18 = v17 + 720. They are estimated from ~7,600 at 25 Nov 17:20 at 120 s/block. `mainnet_activation_set` stays **false**: the heights are finalised from the live tip at testnet sign-off, ~Mon 7 Dec.

§10's "decisions open" list is superseded by this section.

### Commits (on top of `3986288`)

| Commit | What |
|---|---|
| `b88be34` | Merge `multisig` (a910d14..5b5fa11, base 0d151a3): FCMP++ multisig for legacy-format accounts, vendored monero-oxide 31c26d9 with the rand_chacha fix |
| `6d82835` | Merge `wallet-inputs` (8cbce72, f900937, 2fe6f5b) |
| `da81b51` | Wallet TWO PAYMENTS (replaces 8cbce72's mixing policy) |
| `3dded0f` | Zone 300000 approved; pinned test; decision note DECIDED |
| `55a4fca`, `d4925e1` | Heights target (first 6 Jan 2027, then revised to 10 Dec 2026). No compiled change |
| `44b8db1`, `382109a` | TWO PAYMENTS + pool evidence; multisig harness heights from env, pre-rename multisig run |
| `ba89458` | Rename prep: tool rules, `VEYLORAH-COMPAT` markers, `veylorah_` cold-signing names with legacy fallback, MMS wire keys kept |
| `526c851` | **The rename** (tool output only, plus classification-only edits) |
| `d311c5b` | Two comments restored to "upstream Monero" |
| `c37dba7` | Package scripts: testnet FROZEN-FCMP.md / XMRig note; new mainnet candidate package |
| `cba75dd` | Faucet digest-login fix; BUILD-INFO scans; wallet-downgrade rule. **Final code commit; both packages are built from it** |

### Merge conflicts

There were **no textual conflicts**. Checked by hand:
- `src/fcmp_pp/fcmp_pp_rust/Cargo.toml` takes the multisig branch's path dependencies on `external/monero-oxide-veylorah`. That is monero-oxide `31c26d96`, pinned; its only change is that the fcmp++ `multisig` feature enables `rand_chacha`. privacy-merge had not touched that file since the base.
- `tx_builder.cpp` auto-merged.
- Branding from 27bbb72/50f4965 is kept. The merged scripts already used `veylorahd`/`veylorah-wallet-*`.
- Semantic conflict: 8cbce72 (one tx may mix groups) contradicts the owner's decision. It was merged unchanged for history and replaced in `da81b51`.

### Two payments (`da81b51`)

- **transfer / transfer_split** (wallet2, wallet-rpc, wallet-cli):
  - `ALLOW_MIXED_CARROT_PRE_CARROT` is removed. If one group can pay, nothing changes.
  - Otherwise the payment is split into as few transactions as possible, each spending one group. Each round takes the group that can pay most in one tx.
  - The parts deliver the requested amounts to the same destination(s), with the same payment ID.
  - Every proposal is checked: a proposal that spends both groups throws.
- **wallet-cli:** one confirmation that lists each part (amount, fee, group), the total and the total fee.
- **wallet-rpc `transfer`** (one tx by contract) refuses and names the parts and the total fee. **`transfer_split`** sends them.
- **sweep_all / sweep:** one sweep per group.
- **Pool v3** (binary `e86d6bac…`, unchanged) against a mock wallet that pays one batch in two txs:
  - both hashes are recorded, from the reply and from reconciliation;
  - a partial send (part 1 out, then an error) pauses payouts for the operator, with no resend.
  - **No pool code change is needed.** The pool's comments still describe the old refusal behaviour and its 15-destination "one batch = one tx" note; worth updating in the pool's next release.

### Rename (`526c851`)

`rebrand.py report` at the final commit (`contrib/veylorah/final/evidence/rebrand_report.txt`, and every hit in `rebrand_remaining.tsv`): **8740** case-insensitive occurrences remain, paths included:
- **A 898**: copyright lines 880, authorship/credit notices 16, licence attribution and text 2.
- **B 2291**:
  - the vendored `external/monero-oxide-veylorah` 1151; Cargo.lock 88; crate names 46;
  - Trezor 456 (protocol names 277, protob definitions 177, capability 1, firmware coin-app name 1); Ledger 4;
  - paths 254;
  - URLs 134, DNS names 71, supercop API 16;
  - upstream provenance 19, comparisons with and citations of upstream documents 14, third-party products/handles/release files 19, IRC/e-mail/hidden-service/upstream DNS-service names 17, hex-dump example 2 (71).
- **C 19**: FCMP++ generator seeds 12, Blake2b personal 4, `CARROT_PERSONAL_STRING` 1, `HASH_KEY_MESSAGE_SIGNING` 1, Esperanto seed word 1.
- **D 41**: wallet file/cache magics 10, plus 31 marked `VEYLORAH-COMPAT` legacy fallbacks (26 in code, scripts and tests; 5 in this report naming them):
  - legacy `MONERO_*` env vars; <!-- VEYLORAH-COMPAT: names the legacy name -->
  - the `monero:` URI scheme; <!-- VEYLORAH-COMPAT: names the legacy name -->
  - the cold-signing files `unsigned_/signed_monero_tx`, still read; <!-- VEYLORAH-COMPAT: names the legacy name -->
  - the legacy `monero` unit name; <!-- VEYLORAH-COMPAT: names the legacy name -->
  - the faucet's legacy login file;
  - the **MMS JSON wire keys** `source_/destination_monero_address`, kept for co-signers on v0.18 wallets. This is an extension of D beyond file magics, for the owner to confirm; <!-- VEYLORAH-COMPAT: names the legacy wire key -->
  - the deployed v0.18 tool names in the harness and docs.
- **I 0**.
- **E 5491** is not A–D: recorded evidence files (5424, historical program output; rewriting them would falsify the record) and the tool's own rule list (67).

Tool fixes needed before the run (`ba89458`):
- The vendored crate directory and its Cargo paths were not excluded. The first trial rewrote 249 files there.
- An attribution would have been misattributed (a word list "created by Monero contributor" X).
- `mlog.cpp`'s variable would have broken the build.

### Tests on the final build (`contrib/veylorah/final/evidence/`)

| Test | Result |
|---|---|
| `unit_tests_fcmp` | 157 run: 156 passed, 1 skipped (`fcmp_pp.force_init_gen_u_v`, upstream), 0 failed |
| `veylorah_tests` (FCMP++ multisig) | 9/9 |
| multisig e2e suite (V17 = 2100, V18 = 2120) | e2e 33 passed / 0 failed; extra 7/0; rollback S1–S3 refused (no nonce reuse); key images 8/8 wallets with 0 mismatches |
| mixed-input (two payments), v17 + v18 | RESULT PASS, 0 failed checks. Every part spends one group (proved from each tx's key images), and every destination received exactly the requested amount |
| `mainnet/verify-release.py` (`release_check --production`) | PASS; genesis `a1046e79…ad9f`, privacy H 10000, v17/v18 PLACEHOLDER |
| v0.18 + privacy reference vs candidate | Reference accepts candidate blocks 2060..2099 (40/40), rejects v17 block 2100; replay harness P2P route and verified-import route IDENTICAL, issuance matches on both nodes; negative controls refused |
| private testnet v16 → v17 → v18 | Funding checks at 2099/2100/2119/2120/2121 PASS; FCMP++ transfer rct_type 7; post-v18 sweep of 8 ring-era outputs; restart same tip; **issuance model matches from genesis to 2202**; second node IDENTICAL |
| AVX-512 | 0 in all 7 shipped executables and both test binaries. Compile commands are all `-march=x86-64` (424 in build/final, 269 in the public-testnet build) |

Pre-v17 consensus is unchanged:
- mainnet hard-fork table v1–v16;
- privacy H = 10000 (`veylorah_miner_privacy.h` untouched by every commit here);
- genesis and funding (release check).

### Packages (both from `cba75dd`)

- **Public testnet:** `/build/release/veylorah-fcmp-public-testnet.zip`, sha256 `1ddb47a95849af0101bd1b8df01464b5713dc06bed77783a094ebe1882c4ba8a`.
  - Same layout as before, plus `xmrig/`: the light-mode note and the XMRig x86 JIT patch.
  - The previous zip is kept as `…-b36d7ad-superseded.zip`.
  - FROZEN-FCMP.md now states:
    - the 25 Nov decisions;
    - the vendored monero-oxide;
    - that multisig is included;
    - the open items: heights at sign-off, and an independent review, **not done**.
  - Dry-runs on the package:
    - `deploy-testnet.sh --dry-run` PASS with stubbed `ss`/`df`. With the real disk it refuses correctly: 15 GB free in this workspace, 20 GB needed.
    - `check-testnet.sh` PASS against a running package node, with stubbed `ss`/`systemctl`.
    - `uninstall-testnet.sh --dry-run` PASS.
    - faucet end to end: balance, send 2, refusal of 11 and of a mainnet address, legacy login file.
    - qemu64, Nehalem and EPYC-Rome run `--version`.
- **Faucet bug, found and fixed** (`cba75dd`):
  - `faucet.py` got HTTP 401 on every call. The cause: urllib answers the digest challenge on a new connection, and the wallet RPC binds the nonce to the connection.
  - The same failure happens with the pre-rename b36d7ad build, so the faucet had never worked; the rename did not cause it.
- **Mainnet candidate:** `/build/release/veylorah-fcmp-mainnet-candidate.zip`, sha256 `d47f9d8f3d45389803efe2b6d3ddbd90e8128965cb4651673507354db2d9cd9d`.
  - Every document is headed "CANDIDATE — FCMP++ NOT ACTIVE ON MAINNET; heights set at testnet sign-off; do not announce".
  - Contents:
    - `bin/` (wrappers), `libexec/`, `lib/`;
    - SHA256SUMS, SOURCE-HASH.txt, FROZEN-FCMP.md, BUILD-INFO.txt;
    - OPERATOR-GUIDE.md (H10000 structure), README.md, RELEASE-CHECK.md;
    - `tools/` = the mainnet replay harness, `release-check.py` and the frozen launch manifest.
  - It is a dynamic build with bundled libraries, unlike H10000's static build: a static build links OpenSSL's AVX-512 code into `veylorahd`. System glibc ≥ 2.38 and OpenSSL 3 are used. The bundled stock `libsodium.so.23` has CPUID-dispatched AVX-512 code paths (631), as in every earlier package.
  - Versus the H = 10000 release:
    - `release_check --production` output is identical except for the two added FCMP++ PLACEHOLDER lines;
    - the offline mainnet start gives the same genesis, height and hard-fork table for v1–v16;
    - v17/v18 are at 400000000 / 400000720 in the candidate and absent from the H10000 release, so no v17 is reachable.
  - **New revert rule** (OPERATOR-GUIDE §8): a wallet cache saved by this build cannot be loaded by the H = 10000 wallet (tested). The `.keys` file still opens; delete the cache and rescan.

Not run here:
- the live mainnet replay (owner, on the server, after block 10000);
- the real VPS deployment;
- the full upstream `unit_tests`.

---
Veylorah core team — internal engineering
