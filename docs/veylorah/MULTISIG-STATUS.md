# Veylorah FCMP++ multisig: status

Veylorah core team (Oliver Bennett, Eleanor Clarke) — internal engineering. Branch `multisig` (worktree `veylorah-fcmp-msig`), based on master `0d151a3`. That is the frozen Veylorah FCMP++ tree; owner decision: no rebase onto Monero final. Date: 2026-11-25.

**Bottom line.**
- Existing legacy-format multisig wallets can spend after v17/v18, including wallets created and funded before the fork, with no new key exchange.
- New multisig wallets created after the fork work too (tested with 3-of-5).
- Signing is FROST using the unmodified upstream monero-oxide `SalLegacyAlgorithm` (option B). A 2-of-n payout takes three messages.
- A key-share leak through restoring a wallet backup during an open payout was reproduced and is now blocked by two independent layers (§5).
- On a private offline testnet everything passes: the main run (33/33, re-run on the final binaries), the extra run (3-of-5, co-signer submitters, wallet-cli), the Rust tests (14/14) and the C++ tests (9/9).
- Not done: a real Haveno/Cairnport run and a review by a party outside this team (§4). Nothing in this document is an independent audit.

## 1. Commits

| Commit | Content |
|---|---|
| `a910d14` | `external/monero-oxide-veylorah`: monero-oxide `31c26d9`, vendored and pinned. The only change is that the `multisig` feature enables `rand_chacha` (`VEYLORAH-FORK.md`). |
| `cf42768` | `fcmp_pp_rust`: path dependencies on the fork with `multisig` enabled; `src/msig.rs` FFI and 14 tests; `fcmp_pp_msig.h` |
| `19ef9d5` | `multisig/multisig_fcmp.{h,cpp}`, `wallet/wallet2_fcmp_multisig.cpp`, `fcmp_multisig_types.h`; wallet2 / RPC integration |
| `550b8f9` | Fixes found on the testnet (import / tree cache, deep-import rescan, partial-key-image input filter); e2e harness |
| `c86bfe6` | First version of this file and `MULTISIG-CAIRNPORT-SPEC.md` |
| `bfd68ca` | `multisig_fcmp.h`: fix for loading share-key proofs (`std::vector<crypto::signature>` has no length prefix) |
| `9ea9c9a` | docs commit list |
| `77dcc57` | **Anti-rollback**: nonce journal and daemon spent/pool check; stale nonce expiry; public aggregation fingerprints; `rollback_attack.py` |
| `0efd79e` | wallet-cli `sign_multisig` / `submit_multisig` for FCMP++ tx sets |
| `47182a9` | `tests/veylorah` C++ unit tests (`veylorah_tests`). Also the journal fix that treats a missing file as empty. Without it, `77dcc57` alone fails closed on the first use: a liveness bug, not a safety bug. |
| `dbf7d9f` | `msig_e2e_extra.py` (3-of-5, co-signer submitters, wallet-cli); final evidence |
| (this commit) | this file and the spec, updated |

## 2. What is implemented

**Keys.**
- The cryptonote kex shares (`m_multisig_keys`) are converted locally into Lagrange `ThresholdKeys` (CDI conversion).
- Each signer publishes S_E = s_E·G with a Schnorr proof of knowledge bound to (domain, K_s, signer, S_E). It is appended to `export_multisig_info`.
- Import checks:
  - proofs and subgroup membership
  - every share held by exactly n−t+1 signers
  - C(n, t−1) distinct shares
  - Σ S_E = K_s
  - own secrets match
  - the group key matches the account
- Keys are re-derived per call and never persisted.

**Key images.**
- L = x·Hp(O), with x = k_s + offset; the offset is derived with the view key.
- Hp is biased for pre-Carrot outputs, so L equals the CLSAG-era image, and unbiased for Carrot outputs.
- Partial key images in the exported info follow the same rule.
- The aggregate L is checked against the wallet's key image.

**Signing** (general t-of-n state machine):
- `transfer` = proposal + the proposer's commitments.
- Each `sign_multisig` adds the caller's commitment and, once t commitments exist, its share.
- The signer that sees t−1 other shares aggregates (identifiable abort), checks L, and builds the FCMP membership proof and BP+.
- Message counts: 2-of-n takes 3 messages; 3-of-5 takes 5 (P → Q1 → Q2 → Q1 → P).
- Any signer can submit the completed set.

**Co-signer verification** (also run by `describe_transfer`, wallet-cli `sign_multisig`, and the proposer itself):
- every input is an own, unspent, unfrozen output with a full key image, and its opening hint is byte-equal to the local one
- key-image order
- outputs and signable hash rebuilt with the local view key
- Σ in = Σ out + fee
- re-randomizations verify, and the commitments balance

**Nonce safety** (`wallet/fcmp_multisig_safety.{h,cpp}`):
1. Seeds are fresh OS randomness, bound inside the FFI to (signable hash, re-randomized output, y, group key, participant).
2. A seed is persisted before its commitment leaves the wallet, and erased and stored before anything derived from it is released.
3. **Journal.** Before a stored seed is used, its use id is checked against an append-only journal and then written to it with fsync. The id is H(domain ‖ signer ‖ signable hash ‖ output ‖ commitment) and contains no secret. There are two journals:
   - `<wallet file>.fcmp-msig-journal`
   - `<data dir>/fcmp-msig-journal/<H(account‖signer)>.journal` (override: `VEYLORAH_FCMP_MSIG_JOURNAL_DIR`)

   Any read or write problem refuses to sign (fail closed).
4. **Daemon check.** A stored seed is only used while every input key image is neither spent nor in the pool, according to `is_key_image_spent`. It refuses if the daemon cannot be asked.
5. **Expiry.** Nonce records older than 720 blocks (one day), or whose output is spent or gone, are wiped on `transfer`, `sign_multisig` and `export_multisig_info`.

**Interfaces.**
- RPC names and fields are unchanged. `sign_multisig`, `submit_multisig` and `describe_transfer` accept the new set.
- wallet-cli `sign_multisig <file>` verifies, shows the set for confirmation, signs and rewrites the file; `submit_multisig <file>` relays.
- wallet-cli multisig over MMS is unchanged and does not handle the new set.

**Build.**
- `cmake -D ARCH=x86-64`: 410 compile commands, all `-march=x86-64`. Rust uses its default generic target.
- Tests: `cmake -D BUILD_TESTS=ON; make veylorah_tests; tests/veylorah/veylorah_tests`.

## 3. Evidence

Private testnet: `--offline`, 127.0.0.1 only (ports 48280-48295), data in `/build/msig-test`, v17 = 300, v18 = 320. Files are in `contrib/veylorah/testnet-msig/evidence/`.

| What | Command | Result (file) |
|---|---|---|
| Rust FFI tests | `cd src/fcmp_pp/fcmp_pp_rust && cargo test --release -- msig` | `14 passed; 0 failed` (`rust-tests.txt`) |
| C++ unit tests | `build/release/tests/veylorah/veylorah_tests` | `[  PASSED  ] 9 tests.` (`cpp-unit-tests.txt`) |
| Main e2e, first full run | `msig_e2e.py all` | `SUMMARY: 33 passed, 0 failed` (`spend-final.txt`) |
| Main e2e, re-run on final binaries | `msig_e2e.py spend` | `SUMMARY: 33 passed, 0 failed` (`spend-regression-final.txt`) |
| Extra: 3-of-5, co-signer submit, cli | `msig_e2e_extra.py` (cli part: `msig_e2e_extra.py cli`) | 6 + 1 PASS, 0 FAIL (`extra-3of5-cosigner-submit.txt`, `extra-wallet-cli.txt`) |
| Rollback attack before / after the fix | `rollback_attack.py before-fix` / `after-fix` | before: leak in S1 and S2; after: S1–S3 refused (`rollback-attack.txt`) |
| Key images vs daemon | `ki_check.py` | 0 mismatches for all wallets (`key-images-final.txt`) |

What the C++ tests cover:
- real cryptonote kex at 2/2, 2/3 and 3/5, converted to threshold keys
- share announcement round trip (the signature-vector regression) and four tampering cases
- three rejected share sets
- composite key image, biased and unbiased, = x·Hp(O) = the CLSAG-era image
- SA/L through the C++ wrappers for all 3 subsets of 2-of-3 and all 10 of 3-of-5, verified with `fcmp_pp::verify_sal`, with blame on a tampered share
- wrong offset, foreign seed and replayed hash refused
- journal: blocks a restored record, the per-user journal survives the wallet-side one, fail-closed cases
- restored nonce rejection and stale nonce expiry
- tx set serialization

Main e2e:
- All multisig wallets were created at height 90, before the fork, and funded before it with CLSAG transfers and coinbase paid straight to M3/M2.
- The chain crossed into v18 (`hard_fork_info version 18` at 322), then received post-fork Carrot deposits and a Carrot coinbase.
- Checks, all passing:
  - all 6 ordered (proposer, co-signer) pairs of M3 2-of-3
  - M2 2-of-2, both orders
  - escrow payout to buyer, payout to seller, and dispute payout (arbitrator + winner, 80/20). Each has two destinations with the fee subtracted, and each escrow is left at 0 in all three wallets.
  - the five negative checks
  - pre-fork wallet `sweep_all`, leaving 0/0/0
  - single-signer transfer
  - all 14 multisig wallets ready after reopening
  - same balance at every signer
- Every spend confirmed with `rct_type 7`.

Extra run:
- 3-of-5 wallet created at height 898 (after v18). Four signer subsets and orders, each submitted by a co-signer (F2, F1, F4, F5), confirmed at heights 913-946. All five signers report the same balance.
- 2-of-3 pre-fork wallet with co-signer C as submitter, confirmed at height 969.
- wallet-cli: A `sign_multisig`, B `sign_multisig` (completes), A `submit_multisig` (co-signer as submitter), confirmed at height 1119.

Rollback attack (`rollback_attack.py`): P = A, Q = B. After A's `transfer` the wallet files are backed up. The payout completes once. A's files are then restored from the backup, B re-signs the same proposal with a fresh commitment, and A is asked to aggregate again.

| Run | Scenario | Result |
|---|---|---|
| before fix | S1: tx1 not broadcast | second aggregation **succeeded**; log `own_commitment=bb33c1f6…` with `sal_proof=5831603c…` and `sal_proof=3a8356f0…`, i.e. **nonce reused** |
| before fix | S2: tx1 in pool, wallet journal gone | **succeeded**, nonce reused (`1f2e1b22…`: `d505a5ae…` / `e17e1be7…`) |
| after fix | S1 | refused: `this nonce was already used according to the nonce journal` |
| after fix | S2 | refused: `an input of this transaction is already pending in the transaction pool` |
| after fix | S3: both journals deleted, tx1 in pool | refused by the daemon check |

## 4. Not done / known issues

1. **No real Haveno/Cairnport run.** No monero-java integration test.
2. **No review outside this team.** See §5 for what should be reviewed.
3. **Pre-fork CLSAG multisig `transfer` in this tree fails** with `sanity_check_pending_tx: selected_transfers invalid size`. This is beta code in `pending_tx_validation.cpp`, not touched here. Settle pre-fork escrows with the live binaries (spec §1).
4. A hard `rescan_blockchain` on a multisig wallet resets the multisig round counter in memory until the wallet is reopened (upstream `clear()`). The import fallback uses `clear_soft` and is not affected.
5. **An import whose oldest partial output is deeper than the tree-cache reorg depth** triggers a soft rescan from the restore height. It is correct (exercised by M2, E1..E3) but costs a rescan.
6. **The wallet cache is now version 4**, so older binaries cannot read it. Keys files are unchanged. The journal files must not be deleted or restored by operators.
7. **An unfinished signing round does not survive closing or reopening its wallet.** Nonce records read back from wallet storage are wiped before signing, so create a new transfer after reopening. In 2-of-n the proposer is the one affected: its wallet must stay open from `transfer` until it signs the co-signer's reply. This trades liveness for safety: a restored backup can no longer make an old nonce usable.
8. **A signer holding a stored nonce needs a reachable daemon to sign** (fail closed). Signers that complete round 1 sign immediately and do not need one: in 2-of-n that is every co-signer.
9. **Limits:** at most 16 signers; legacy-hierarchy accounts only.
10. **Reporting gaps:** `describe_transfer` reports `weight` 0 for incomplete sets, and the cli confirmation prints "min ring size 0".
11. **Tooling:** rustc 1.97.0 (the pinned 1.97.1 was not available offline).

## 5. Security notes for review

- **Rollback (fixed, defence in depth).** A nonce is usable only in the wallet process that created it. That state is never stored, so loading or restoring a wallet marks every cached nonce unusable and it is wiped before signing. Rolling back both journals therefore cannot bring a nonce back, even when the first completed transaction was withheld. The journals still stop repeated use within one process, and the daemon check still stops use once a transaction is in the pool or on chain. Keep the per-user journal directory out of wallet backups, and broadcast completed payouts promptly.
- **Proposal integrity.** The co-signer rebuilds outputs, hash and balance from its own view key. Where the money goes is still Cairnport's decision: keep checking `describe_transfer` recipients and fee.
- **Identifiable abort.** An invalid share names the signer's key. A forged key-image share is blamed (Rust test). An aggregate L different from the expected key image aborts.
- **FFI.** Stateless, inputs validated, no panic paths (`panic=abort`), `Zeroizing` secrets. C++ wipes offsets, y, seeds and serialized keys.
- **Review items:**
  1. CDI conversion and the share PoK
  2. seed binding
  3. `SalLegacyAlgorithm` with `ThresholdKeys::offset` (upstream TODO, `legacy_multisig.rs:158`)
  4. `wallet2_fcmp_multisig.cpp` verification
  5. the journal and daemon-check ordering in `sign_fcmp_multisig_tx`
  6. the import / tree-cache changes

— Veylorah core team (Oliver Bennett, Eleanor Clarke) — internal engineering
