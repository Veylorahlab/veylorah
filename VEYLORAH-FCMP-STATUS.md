# Veylorah on FCMP++/Carrot: status

Repository: `/build/veylorah`, built on Monero `v0.19.0.0-beta.3.1` (commit d80596a).
Strategy (owner approved): rebase Veylorah's changes onto the beta, use **Option A** for funding (Carrot funding outputs with deterministic public anchors), run testnet first, and leave the mainnet activation height as an explicit constant for the owner to set.

> **Update (branch `privacy-merge`).** The v16 miner-privacy rule (H ≤ h < v17) is now ported. Testnet release heights are therefore privacy H = 2000, v17 = 2100, v18 = 2120; the testnet heights quoted below (300/320) are those of the earlier run, made before the privacy rule was ported. Cross-build checks, the full validation suite, upstream tests, performance, compatibility and the public-testnet package are in **FCMP-REPORT.md**.

**Bottom line.** The rebased tree builds. On a private offline testnet it crossed v17 and v18 with every check below passing, and it validates live-built pre-fork blocks with identical hashes and emission. Testing is limited to local offline networks. **This is not ready for mainnet activation** (see sections 6 and 7). As the code stands, a mainnet build keeps today's v16 rules at every reachable height, because the v17 height is a far-future placeholder.

---

## 1. Commits

| Commit | Content |
|---|---|
| `42b8ab7` | Pristine import of the beta, with the upstream submodule pins |
| `30ab83c` | Network identity, branding and mainnet guards (prefixes, ports, NETWORK_ID, genesis, seeds, checkpoints off, update checks off, validation isolation, `veylorah_mainnet_config.h`, wallet hardening, `mainnet/` tooling copied unchanged) |
| `0c2890d` | Hard-fork tables: v1..v16 at heights 1..16 exactly as live; v17/v18 from `src/veylorah_upgrade_heights.h` |
| `dcf1e57` | Pre-v17 funding consensus ported verbatim (reward policy, funding-v1 deterministic key, 5-output legacy coinbase, validator, zero-output mainnet genesis exemption) |
| `7d3399f` | Wallet: the legacy-output exclusion is adapted to the beta, which has no light-wallet mode |
| `1c42f87` | Option A (Carrot funding at v17+), block-template RPC fix plus `miner_output_index`, stressnet rollback hack disabled, release gate, `veylorah_coinbase_tool` |
| `29fd03a` | Testnet scenario scripts, recorded evidence, mainnet replay comparison script |

The launch manifest (`mainnet/launch-manifest.json`) is byte-identical to the live tree. Its sha256 is `db1d8119…d881` and its digest field is `d4d3c5dd…6f06`.

### Activation constants (`src/veylorah_upgrade_heights.h`)
- **Testnet:** v17 = 300, v18 = 320.
- **Mainnet:** v17 = 400000000 and v18 = 400000720. These are **placeholders**, far in the future and below `CRYPTONOTE_MAX_BLOCK_NUMBER`. `mainnet_activation_set = false`.
- There is no runtime override. A static_assert in `hardforks.cpp` blocks the build if `mainnet_activation_set` is turned on while the stressnet `CRYPTONOTE_BLOCK_GRANTED_FULL_REWARD_ZONE_V17 = 10000000` is still configured.

### Option A as implemented (`src/cryptonote_core/cryptonote_tx_utils.cpp`)
- **Funding anchor.** anchor_i(h) = first 16 bytes of `keccak("Veylorah/mainnet/funding-v2/" + manifest_sha256 + "/" + h + "/" + i)`. The testnet domain is `Veylorah/devnet/funding-v2/`.
- **Construction.** One miner enote with a random anchor, plus 4 funding enotes built with `carrot::get_coinbase_enote_v1`. The 5 enotes are sorted by one-time address and the ephemeral pubkeys (D_e) go in `tx_extra_additional_pub_keys`. There is no main tx pubkey.
- **Validation:**
  1. Exactly 5 `txout_to_carrot_v1` outputs.
  2. tx_extra holds exactly one additional-pubkeys field with 5 keys, and otherwise only nonce or padding.
  3. Each expected funding enote (K_o, view tag, encrypted anchor, amount **and D_e**) appears exactly once.
  4. The single remaining output pays miner share + fees.

  The upstream exact-sum and ordering rules still apply.
- **Frozen legacy rules.** The pre-v17 funding-v1 code is unchanged, and it is selected whenever hf < 17.
- **Mining RPC.** `get_block_template` now finds the reserved nonce after the last additional pubkey and checks that a nonce tag follows it. A new field, `miner_output_index`, reports which output is the miner's.

### Which Veylorah wallet patches still matter
- **Still active:** `get_approximate_blockchain_height = 0`, stagenet refusal, strict TLS, `stopBackgroundRefresh`, extended `get_version`.
- **Obsolete after v17/v18:**
  - `coinbase_decoy_allowance.h` and `legacy_output_policy.h` are only reached by ring (CLSAG) construction. They are obsolete from v17 for new outputs and dead from v18, because FCMP++ has no decoys. They are kept so wallet behaviour before the fork is unchanged.
  - `v2height` leeway: only the pre-FCMP++ unlock path uses it.
  - Bootstrap-daemon restriction in `core_rpc_server`: dropped, because the beta removed the feature.

---

## 2. Build

```
git clone/copy the repo; cd veylorah-fcmp
contrib/veylorah/fetch-submodules.sh          # gtest, mx25519, randomx, rapidjson, supercop at pinned commits
# Rust toolchain required (tested rustc 1.97.0); cargo fetches monero-oxide crates (crates.io + github)
mkdir -p build/release && cd build/release
cmake -D CMAKE_BUILD_TYPE=Release -D BUILD_TESTS=OFF ../..
make -j2 daemon simplewallet wallet_rpc_server veylorah_release_check veylorah_coinbase_tool blockchain_import blockchain_export
```

The build produces these binaries in `build/release/bin`: `veylorahd`, `veylorah-wallet-cli`, `veylorah-wallet-rpc`, `veylorah_release_check`, `veylorah_coinbase_tool`, `veylorah-blockchain-import` and `veylorah-blockchain-export` (renamed from the upstream `monero-blockchain-*` names on the mainnet-candidate branch). <!-- VEYLORAH-COMPAT: names of the deployed v0.18 tools -->

Two compile errors came up during the rebase, and both are fixed:
- A missing `carrot_core/enote_utils.h` include.
- The `m_light_wallet` reference, which no longer exists in the beta.

---

## 3. Test evidence

All runs used private testnets with `--offline`, bound to 127.0.0.1, with `--fixed-difficulty 1` (allowed on testnet only; refused on mainnet). One RandomX miner ran at a time.

Scripts are in `contrib/veylorah/testnet/`. The full outputs are in `contrib/veylorah/testnet/evidence/`, and the file names below refer to that directory.

**How blocks were made.** Most blocks came from the daemon's built-in miner (`start_mining`). The last ≤40 blocks before each checkpoint height were added from the daemon's own `get_block_template` and `submit_block`, so the scenario could stop at exact heights. This also exercised the template RPC on both sides of the fork.

**Wallets.** A (miner), B and C are fresh wallets. `fund0..fund3` were restored from the public testnet funding keys in `veylorah_dev_funding_address` (spend/view = 0x65/0x66, 0x67/0x68, 0x69/0x6a, 0x6b/0x6c).

**Interruption.** The run was interrupted once by a machine restart during the sweep phase. The node data persisted, and the sweeps for fund1..fund3 were resumed (`run_spend.log`).

### 3.0 Identity and pre-fork release gates
- `release_check.txt` shows `veylorah_release_check --production <manifest values>` printing `Genesis: a1046e79…ad9f` and `PASS: PRODUCTION identity and funding verification`.
- `mainnet_smoke.txt` covers an offline mainnet start:
  - The genesis hash equals the manifest value.
  - The fork table is v1..v16 as live.
  - `--fixed-difficulty` is refused with "Fixed difficulty is forbidden in production mainnet builds".
- The testnet genesis is `ba3e48688b…c46b`, which equals the live testnet checkpoint.

### 3.1 Pre-fork activity (`run_prefork.log`, `transfers.txt`, `wallets.txt`)
- There were 10 ordinary CLSAG transfers between A, B and C at heights 90–212.
- Snapshot at height 290:
  - Each funding wallet held 274 legacy funding outputs.
  - A held 310 outputs, including 18 pre-RCT coinbase outputs from heights 1–3 and coinbases that were still locked.
- `get_coinbase_tx_sum(0,290)` gave emission 10165491181124488 and fee 26792400000.
- The pre-fork template at h=200 had a legacy 5-output layout and `validate_veylorah_funding PASS`.

### 3.2 Crossing v17/v18 (`fork_blocks.txt`, `chain.txt`)
| Block | major_version | Coinbase |
|---|---|---|
| 299 | 16 | Legacy: main tx pubkey, miner at index 0 |
| 300 | 17 | Carrot: no main pubkey, 5 additional pubkeys, outputs sorted; 4 outputs tagged `fund_i (K_o,vt,anchor_enc,D_e,amount match)` by independent recomputation |
| 320 | 18 | Same Carrot layout |

`hard_fork_info` at height 335 reports version 18 and `earliest_height` 320.

### 3.3 (a) Chain continues
- The chain reached height 406.
- After the fork, blocks were produced by the built-in miner and by the template RPC, including 17 FCMP++ sweep transactions.
- The tx pool was empty after the confirmation blocks (`spend.txt`).

### 3.4 (b) Pre-fork outputs found and spent after v18
After a hard rescan at height 380, every pre-fork output was found again (`rescan.txt`; the rows tagged `corrected key` are the valid comparison):

```
A: pre-fork outputs=310 found after rescan=310 missing=0
B: 7/7   C: 7/7   fund0..fund3: 274/274 each, missing=0
```

Sweeps after v18 (`run_spend.log`) used tx version 2 with `rct_type=7` (RCTTypeFcmpPlusPlus). For example, A sent 3 txs with 128+128+70 inputs, and each funding wallet sent 3 txs. All sweep transactions confirmed (`run_confirm.log`):

```
A: pre-fork outputs=310 now spent=310 unspent=0
B: 7/7 spent   C: 7/7 spent   fund0..fund3: 274/274 spent each
A: pre-RCT coinbase outputs (heights 1-3): 18, spent 18
A: coinbase outputs from heights 241-299 (still locked at the v17 boundary): 59, spent 59
fund0..3: post-fork Carrot funding outputs spent 27/29/31/33 (those unlocked at sweep time)
```

The merge map had flagged spending pre-RCT outputs through the FCMP++ path as unverified. It works in this run.

### 3.5 (c) Emission continuity (`emission.txt`)
An independent Python model of `get_block_reward` (including the v2/v3 rounding the miner applies) was compared with each block's coinbase total minus fees, for heights 0..405.

```
MODEL: blocks 0..405 expected total emission=14244181866656285, total fees=36519264400, mismatches=0
DAEMON get_coinbase_tx_sum(0,406): emission_amount 14244181866656285, fee_amount 36519264400
emission_amount == model: True ; fee_amount == fees seen: True
pre-fork range (0,290) before fork == after fork: identical=True
pre-fork block hashes unchanged after fork, wallets, sweeps: True
```

### 3.6 (d) Post-fork funding and miner privacy
- **Funding audit** (`funding_audit.txt`). Every funded block at 16..405 was recomputed by `veylorah_coinbase_tool` using the fees observed in that block: `legacy-valid=284 carrot-valid=106 failures=0`. The post-fork blocks with sweep fees are included.
- **Linkability check** (`linkability.txt`). The test asks whether miner address A can be matched against a coinbase using public data only:
  - Before v17, blocks 250 and 299: **linkable**. This is the known §3.4 finding on the live chain.
  - From v17, blocks 300 and 330: `no match (not linkable from public data)`.
  - This shows the specific leak is closed. It is not a general proof of unlinkability.

### 3.7 (e) Negative tests (`negative.txt`, daemon log)
Tampered daemon templates were submitted with `submit_block`. Outputs were re-sorted, so the only rule under test is the funding rule.

| Mutation | Result | Daemon log |
|---|---|---|
| Pre-fork `legacy-amount` (fund −1, miner +1) | `Block not accepted` | `Invalid Veylorah six-year funding allocation` |
| v18 `amount` (fund −1, miner +1, sum unchanged) | rejected | same |
| v18 `destination` (fund paid to attacker with the correct anchor) | rejected | same |
| v18 `anchor` (correct destination, random anchor) | rejected | same |
| v18 `ephemeral` (correct K_o/vt/anchor_enc, wrong D_e; the griefing case) | rejected | same |
| v18 `extra-output` (6 outputs) | rejected | same |
| v18 `none` (control, re-serialised unchanged) | **accepted** (height 337→338) | — |

### 3.8 Pool template RPC (`rpc_template.txt`)
At v18, `get_block_template` with reserve_size 8 and 60 returned `reserved_offset=508` and a valid `miner_output_index`. After pool bytes were written at the reserved offset, the blob still validated, and `submit_block` accepted it (heights 335→336→337).

### 3.9 Interoperability with the live binary
The reference was the live `veylorahd` v0.18.5.4, built from `/build/vey-core`, whose `src/` is byte-identical to the live source (`live_binaries.txt`). Blocks were replayed over local RPC (`send_raw_transaction` + `submit_block`) with full validation.

- **New → live** (`interop_new_to_live.txt`). The live binary accepted blocks 1..299 from the new binary, including the user transactions:
  - Block hashes 0..299 are identical.
  - `get_coinbase_tx_sum(0,300)` is equal on both nodes.
  - Block 300 (v17) is rejected by the live binary (`Wrong block blob`). This is expected, because v17 is a hard fork.
- **Live → new** (`interop_live_to_new.txt`). The live binary mined its own chain to 130, with 3 live-wallet transfers. A fresh new-binary node accepted all 129 blocks:
  - Hashes are identical.
  - `get_coinbase_tx_sum(0,130)` is equal (emission 4538229933797816, fee 7008000000).
- **Byte identity** (`byte_identity_funding.txt`). For heights 16..129, the coinbases built by the live and the new binary on separate chains have identical funding outputs (amount, key, view tag), deterministic tx pubkey, unlock_time and version in all 114 blocks.

---

## 4. Mainnet replay procedure (owner, on own server)

Goal: show that the new binary accepts the real mainnet history unchanged, below the fork height.

1. **Build** this repository at the tagged commit, keeping the placeholder mainnet heights. Then run:
   ```
   bin/veylorah_release_check --production <genesis_hash> <manifest_sha256> <network_id> <4 funding addresses> <2 seeds>
   ```
   Use the values from `mainnet/launch-manifest.json`. The expected output is `PASS: PRODUCTION ...`.
2. **Never point the new binary at the live node's data directory.** The beta migrates the LMDB schema from v5 to v6, which is one-way. Use a new directory.
3. **Sync a fresh node** from your own nodes, on different ports, with RPC on loopback:
   ```
   ./veylorahd --data-dir /srv/veylorah-fcmp-replay \
     --p2p-bind-port 58180 --rpc-bind-ip 127.0.0.1 --rpc-bind-port 58181 --no-zmq --no-igd --hide-my-port \
     --add-exclusive-node 85.190.118.134:58080 --add-exclusive-node 85.190.118.82:58080 --non-interactive
   ```
   P2P compatibility between the v0.18 peers and this build was **not tested here**, because all testing was offline.

   If the sync stalls, use the offline route instead:
   - Export with the live v0.18 tools (still named upstream-style there): `monero-blockchain-export --data-dir <live dir> --output-file chain.raw`. Stop the live node first, or use a copy of its data directory. <!-- VEYLORAH-COMPAT: name of the deployed v0.18 tool -->
   - Import with the new build: `veylorah-blockchain-import --data-dir /srv/veylorah-fcmp-replay --input-file chain.raw`. Verification is on by default; do **not** use `--dangerous-unverified-import`.
4. **Wait** until the replay node reaches the live height (`get_info`).
5. **Compare** (read-only):
   ```
   contrib/veylorah/mainnet-replay-compare.py http://127.0.0.1:58081 http://127.0.0.1:58181
   ```
   This compares every block hash, reward and major version, and `get_coinbase_tx_sum(0,H)`. A good run ends with `RESULT: PASS`.
6. **Spot-check funding** on a few blocks:
   ```
   veylorah_coinbase_tool inspect mainnet <blob from get_block> <block fees>
   ```
   Each should print `validate_veylorah_funding PASS`.
7. **Wallets:** open copies of existing wallets with the new `veylorah-wallet-cli` against the replay node and `rescan_bc`. Balances should equal the live ones. In-place migration of 0.18 wallet caches was **not tested**.

---

## 5. Not done

- **Upgrade manifest.** There is no `mainnet/upgrade-v17.json`, and `verify-release.py` / `release_check.cpp` were not extended. Carrot funding known-answer vectors at H17−1, H17, funding_end−1 and funding_end are not frozen yet. There is no second independent (Python) implementation of Option A.
- **Tests.** No unit or core tests were added to `tests/`; validation was done through the end-to-end runs above. The beta's own test suites were not run (`BUILD_TESTS=OFF`).
- **Mainnet values.** H17/H18 for mainnet are not chosen. The production `FULL_REWARD_ZONE_V17` is not chosen. The release name and version string are unchanged ("Mainnet Candidate", 0.19.0.0-beta.3.1).
- **Ecosystem.** Pool, explorer, XMRig (RandomX v2 plus commitment) and wallet-app/FFI/Rust cross-compilation were not updated.
- **Multisig.** No FCMP++ multisig. Owner decision: a separate workstream using the three-message signing flow. Multisig wallets cannot spend from v18 until that exists.
- **P2P.** No test between this build and v0.18 nodes; everything ran offline.
- **Real mainnet data.** The real mainnet chain has not been replayed (section 4), and the DB migration v5→v6 has not been tested on real mainnet data.
- **Testnet long-term window.** The beta's testnet-only shortened long-term weight window from v17 (`blockchain.cpp`, "stressnet" lt window) was left as is. It affects testnet only.

## 6. Known risks

1. **Beta consensus.** Proof formats and rules can still change before Monero's final v0.19. Activating mainnet on the beta locks them in, or forces another hard fork later. Recommendation: activate on mainnet only after the final tag and its audits.
2. **Option A is new consensus code.** It needs external review and frozen test vectors before mainnet. Its correctness rests on Carrot's `get_coinbase_enote_v1` being deterministic, which holds in the beta.
3. **Zero anchor.** An all-zero derived funding anchor (probability 2⁻¹²⁸) would make the funding enote fail its construction check, and blocks at that height could not be built. This was accepted, not engineered around.
4. **Historical linkability.** Miner outputs before the fork stay linkable (the §3.4 finding). The fix applies only from v17.
5. **Hard fork.** v0.18 nodes reject v17 blocks (confirmed). Every node, pool and wallet must upgrade before H17, and existing 0.18 wallets get one ring-signature "hop" during v17 only.
6. **Fork-warning state.** The fork-warning state changes only cosmetically: with the 2100 placeholder timestamp, `get_state` reports Ready instead of LikelyForked.
7. **Testnet heights.** Testnet now forks at 300/320, so any existing Veylorah testnet longer than 300 blocks will split.

---
Veylorah core team — internal engineering
