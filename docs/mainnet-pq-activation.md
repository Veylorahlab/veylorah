# Mainnet activation of post-quantum payments (fork version 19)

Branch `mainnet/pq-activation`, based on `testnet-unified`. This page is for node
operators, miners, the pool, exchanges and the reviewer.

**Post-quantum payments are experimental.** They are post-quantum in design: the proofs
are hash-based and the note encryption uses ML-KEM-768 with X25519. That does not make
them "quantum-proof", and nothing here should be described that way. The design and its
code have not had an independent review, and the proof system's own lab verdict is
"fail for release" (see "Open points" below). Treat the PQ pool as a new, experimental
part of the chain: do not move into it more than you can afford to lose.

## Summary

| | |
|---|---|
| Fork version | 19 |
| Activation height | **32410** (`pq::MAINNET_PQ_ACTIVATION_HEIGHT`, `src/pq/pq_config.h`) |
| Expected time | **shortly after midnight on 1 January 2027 (UK time, which is UTC in winter)** |
| Notice | short: about two days from the release |
| Rules | the test network's, unchanged (see [testnet-unified.md](testnet-unified.md)) |
| Profile | A8 (49,152-byte frame) only; A9 stays off on mainnet |
| Network tag | `VEYMAIN1` (test network `VEYTEST1`, regtest `SYNTH001`) |
| Who must upgrade | every node, every miner, the pool, every exchange and service wallet |

Block 30,594 was mined at 13:24:56 UTC on 29 December 2026. At the 120-second target,
block 32,410 comes about 1,816 blocks (about 60.5 hours) later, around 02:00 UTC on
1 January 2027; midnight itself falls near block 32,352. The margin is deliberate, so that
the fork does not come before midnight if blocks are faster than the target. The real time
depends on the hash rate: faster blocks bring it forward, slower ones push it back. The
time in the fork table (the "expected time" used for the fork-status messages) is derived
from the height and is not a consensus rule.

**Changing the height.** It is set once, in `src/pq/pq_config.h`:

    constexpr uint64_t MAINNET_PQ_ACTIVATION_HEIGHT = 32410;

Everything else (the fork table, the expected time, the static assertions, the tests and
`tests/pq/regtest-e2e.py`) follows from it. There is deliberately no build option or
command-line switch for it: a node built with another value forks off at the lower of the
two heights. If the value changes before release, change only that line, rebuild, rerun the
tests below and update this page.

## What changes at height 32410

From the first block at fork version 19:

- **PQ payments**: a new transaction kind, `03 | 08 | frame` (49,152 bytes), a two-input,
  two-output private payment inside a separate pool of notes, proven with a hash-based
  proof. Its fee is public.
- **Deposits**: an ordinary FCMP++ transaction whose extra field carries the 51-byte
  marker `02 31 d0 "VEYPQDEP" | opening | amount` moves a public amount of VEY into the PQ
  pool. The amount is taken out of what the block's miner may claim.
- **Withdrawals**: a PQ payment followed by a 163-byte descriptor pays a public amount out
  of the pool to one ordinary output. The amount and the output are public.
- The rules (in order) and the supply accounting are those of the test network: see
  "Consensus rules added" and "Withdrawals" in [testnet-unified.md](testnet-unified.md).
  The only mainnet-specific values are the height, the network tag and the profile.
- **Network tag `VEYMAIN1`.** The proof covers the tag, so a frame made for the test
  network or regtest is invalid on mainnet and the other way round. The withdrawal context
  is `57 | first 23 bytes of SHA3-256("VEYPQWD1" | network tag | profile | descriptor)`,
  so the mainnet tag also separates mainnet withdrawal descriptors from every other
  network's. Static assertions in `pq_config.h` refuse a tag that another network uses.

**Before height 32410 nothing changes in what is valid.** The blocks a node of this
release accepts below the height are exactly the blocks the current release accepts:

- A PQ payment (transaction version 3) below the height is refused on every path. The
  current release refuses it because its parser does not know version 3; this release
  parses it and then refuses it by the fork-version rule: the transaction pool says "not
  active" (`NOT_ACTIVE`), and a block holding one is invalid because no PQ block can be
  opened below version 19 (`NO_BLOCK`). Two visible differences: the refusal reason in
  logs and RPC answers, and that a peer relaying one is not disconnected for it (on the
  test network the same rule avoids dropping peers that are one block ahead at the fork).
- A deposit marker in a block below the height means nothing, as today: the miner may
  claim the whole declared fee. The transaction pool of this release does not take or
  relay a marked transaction before activation (policy only, not consensus).
- Every other rule up to version 18 is untouched.

What does change before the height:

- **Block templates vote for version 19.** A block template's minor version is the
  newest version the node knows, so upgraded miners produce blocks with minor version 19
  (major version 18) before the fork. Current nodes accept that: the minor version only has
  to be at least the current version.
- **The database gains an empty table** (`pq_blocks`) the first time this release opens a
  mainnet `data.mdb` read-write. It stays empty until the height. The current release
  ignores it, so the database can still be opened by the current release before the fork.
- The daemon runs the PQ verifier's self-test at start-up and refuses to start if it fails
  (as on the test network).
- `get_pq_info` reports `"permitted": true`, `"active": false` and the activation height.

Stagenet is unchanged: it has no FCMP++ fork, so it gets no PQ fork either. Its node and
wallet keep refusing PQ payments exactly as before (`NETWORK_FORBIDDEN`). Release builds
refuse stagenet anyway.

## What each party must do

**Everyone: upgrade before block 32410.** After the height, a node of the current release
cannot follow the chain: it cannot parse the first block that holds a PQ payment and will
stay on its own chain (or stop at the fork block). A wallet of the current release stops
refreshing at the first such block (it cannot parse the transaction). The fork cannot be
undone (see below).

**Node operators**

1. Install the release built from this branch (all three programs: `veylorahd`,
   `veylorah-wallet-cli`, `veylorah-wallet-rpc`) before block 32410. Run it on the same data
   directory; no resync is needed.
2. Check after start-up: the log says `Post-quantum payments (experimental) are compiled in
   for this network, fork height 32410`, and

       curl -s http://127.0.0.1:58081/json_rpc -d '{"jsonrpc":"2.0","id":"0","method":"get_pq_info"}'

   shows `"permitted": true`, `"active": false` (until the height) and
   `"activation_height": 32410`.
3. Have about 3 GB of free memory on any machine that will build PQ payments with a wallet
   (proving). The daemon itself proves nothing; verifying a PQ payment takes a fraction of
   a second.
4. Do not run a node of the current release past the height.

**Miners**

- Solo miners: upgrade the daemon; nothing else changes. Proof of work is RandomX v2 as
  since version 17. Blocks from the height have major version 19.
- Blocks made by the daemon's own template include PQ payments and deposits and pay the
  miner the right fee. `get_miner_data` (external template builders) leaves them out,
  because they change what a block may pay its miner.

**The pool (pool.veylorah.co.uk)**

- Upgrade the pool's daemon and its payout wallet (`veylorah-wallet-rpc`) before the
  height. An old payout wallet stops refreshing at the first PQ payment.
- If the pool software checks the block major version or parses block blobs itself, make
  sure version 19 is accepted. Templates from `get_block_template` are built by the daemon
  and need nothing new.
- The pool does not need to use PQ payments; payouts stay ordinary transactions.

**Exchanges and services (Cairnport, VEY Pay, explorers)**

- Upgrade every daemon and wallet (including `veylorah-wallet-rpc`) before the height.
- Ordinary deposits and withdrawals do not change. PQ notes are separate: a PQ payment
  never shows up as an ordinary incoming transfer.
- A **PQ withdrawal** creates an ordinary output that a normal wallet sees and spends like
  any other output, after the usual 10-block lock. Its amount is public.
- Explorers and tools that parse transactions themselves must accept transaction
  version 3 (`03 | profile | frame [| descriptor]`); its id is the hash of the whole blob,
  its weight is its size, and nothing in it can be pruned. `get_transactions` shows its fee
  as 0 in the generic fee field (the fee is inside the frame).
- Do not offer PQ payments to customers as a finished product: they are experimental.

**Wallet users**

- PQ commands (`pq_address`, `pq_seed`, `pq_deposit`, `pq_balance`/`pq_scan`, `pq_send`,
  `pq_withdraw`, and the same methods over wallet RPC) are refused on mainnet until the
  connected daemon's chain is at the height. They print a warning that PQ payments are
  experimental.
- **The PQ seed is separate from the 25-word seed** and must be backed up on its own
  (`pq_seed`). Restoring a wallet from its 25 words does not restore PQ notes.
- One PQ address per wallet, at most two notes spent per payment, proving takes 15 seconds
  to over a minute and about 2.4 GB of memory, no hardware wallet, multisig or view-only
  support, nothing in the GUI wallets. See "Known limits" in
  [testnet-unified.md](testnet-unified.md).

## No rollback

A hard fork cannot be undone once the chain is past it:

- From height 32410 the chain may hold PQ payments, deposits and withdrawals. Removing the
  rules later would mean a new fork whose handling of the PQ pool (notes, balance, the
  coins deposited into it) would have to be decided then; coins in the pool could not
  simply be returned.
- Going back to the current release after the height is not possible: it cannot read the
  chain.
- Before the height, going back is possible (the empty `pq_blocks` table is ignored), but
  every node that stays on this release will fork at 32410 whatever others do. Moving the
  height means a new release that every node installs before the old height.
- A problem found after activation can be handled only by a further fork (for example one
  that stops new PQ payments and deposits). Plan for that before activation: who decides,
  and how fast a release can be made.

## How it was checked

Run on this branch (Linux x86_64, 2 cores, Release build, Rust 1.97.0), with the height at
32410:

| What | Result |
|---|---|
| `unit_tests_pq` | 54 passed (44 before, plus the mainnet tests below and the third network of `pq_chain`) |
| `unit_tests` (full suite) | 1,630 passed, 6 failed: `DNSResolver.*` (4) and `AddressFromURL.*` (2), which need DNS on the internet; the build machine has none, and the base commit fails the same 6 here (in CI, where DNS works, they pass) |
| `src/fcmp_pp/fcmp_pp_rust`: `cargo test --release --locked` | 26 passed |
| `tools/fcmp-vectors`: `cargo test --release --locked` | 2 passed: byte-identical to the 0.5.5 baseline, every baseline proof verifies |
| `src/pq/pq_rust`: `cargo test --release --locked` | 16 passed, 1 ignored (the every-bit test) |
| `tests/pq/regtest-e2e.py` | 87 checks passed (the last 12 now on a mainnet daemon before activation) |
| `tests/pq/regtest-hash-rooted.py` | 20 checks passed |
| `veylorah_release_check` | builds; prints the v19 height and the mainnet tag |
| CI on the branch | see the branch report; compare with `testnet-unified`, where `functional_tests_rpc` already fails on Ubuntu 24.04 |

No Rust code changed, so the FCMP++ library and the PQ verifier are the ones of
`testnet-unified`.

Mainnet tests added (`tests/unit_tests/`):

- `pq_payment.mainnet_activation_entry`: entry, version 19, height, A8 only, tag
  `VEYMAIN1`, tags distinct.
- `pq_payment.mainnet_inactive_before_the_fork`: a valid mainnet frame is `NOT_ACTIVE` at
  versions 0 to 18 and accepted at 19.
- `pq_payment.mainnet_and_other_networks_refuse_each_others_frames`: testnet and regtest
  frames refused on mainnet, the mainnet frame refused on both; relabelling a frame's tag
  makes the proof fail; A9 refused on mainnet.
- `pq_chain.deposit_pay_and_double_spend/2`: the whole funded scenario on a mainnet pool
  (deposits, payment with its proof, double spends, disconnecting).
- `pq_node.mainnet_fork_table_ends_with_the_pq_entry`,
  `pq_node.mainnet_heights_map_to_fork_versions`: on a real mainnet chain object, height
  32409 is version 18, 32410 is version 19; the v17/v18 schedule is unchanged.
- `pq_node.mainnet_refuses_pq_payments_and_deposits_before_the_activation_height`: at the
  version of height 32409, a valid mainnet payment (and testnet and regtest ones) is refused
  by the transaction pool by every relay method and by the block entry points; a deposit
  marker is inert in a block and refused by the pool; nothing changes.
- `pq_node.mainnet_applies_the_pq_rules_from_the_activation_height`: at the version of
  height 32410 the mainnet payment passes every rule up to the anchor, testnet and regtest
  frames fail at their tag, deposits credit the pool, an uncovered deposit is invalid.
- `pq_node.mainnet_wallet_has_no_pq_functions_before_activation`, and the stagenet tests
  that keep the old refusals (`pq_node.stagenet_*`, `pq_payment.stagenet_*`).
- `pq_withdrawal.the_proof_binds_the_descriptor`: the mainnet withdrawal context differs
  from the testnet and regtest ones for the same descriptor;
  `pq_withdrawal.mainnet_and_stagenet_nodes_refuse_this_withdrawal`.
- `tests/pq/regtest-e2e.py`, last part: a running mainnet daemon reports the activation
  height and refuses a payment, a second spend, a withdrawal and a deposit before it.

Not done here: replaying the existing mainnet chain through this build (no copy of the
mainnet chain on the build machine). Do it before release (checklist item 6).

## Open points that need a decision

1. **Independent review.** [pq-testnet.md](pq-testnet.md), "For the reviewer", item 1:
   the lab's own verdict on the proof design is "fail for release": its security
   (128 conjectured and 108 list-decoding bits for A8 rest on a model not shown to apply to
   the shared commitment), zero-knowledge, negative-suite and portability gates are open,
   and Plonky3 is pinned to a release candidate. That page called it "acceptable for a test
   network with worthless coins and for nothing else". Shipping on mainnet overrides that,
   and should be an explicit, written decision of the owner with Ashar's review.
2. **The height.** 32410 targets shortly after midnight UK time; the final value depends on
   the block-time check before release. At the 120-second target the block falls around
   02:00 UTC; if the owner wants it closer to midnight, a lower height (midnight is near
   32,352 at the target rate) increases the risk of landing before midnight.
3. **Notice.** About two days. Everyone who runs a node or a service wallet must have
   upgraded by then.
4. **Peers relaying PQ payments before the height** are not disconnected (as on the test
   network). Making that a drop offence on mainnet is a one-line change, if wanted.
5. **The guix build and release packaging** of this branch are those of `testnet-unified`
   (see its "Known limits"; the Guix vendored-dependency hash is not updated). The release
   needs its packages built and checked as for v0.19.1.0.
6. Hash-rooted accounts (`--hash-rooted-account`) stay test-network only; they are not part
   of this activation.

## Reviewer checklist (Ashar)

1. `src/pq/pq_config.h`: `MAINNET_PQ_ACTIVATION_HEIGHT` is the only definition of the
   height; `mainnet_pq_hard_fork`, `network_permitted`, `activation`, `profile_enabled`,
   `network_tag` and the static assertions at the end. Confirm stagenet is still refused
   and that A9 is off on mainnet with no switch.
2. `src/hardforks/hardforks.cpp`: entry 19 appended to the mainnet table only; the
   assertions (19 entries, `MAX_HF_VERSION == 19`, PQ height above the v18 height).
3. `src/cryptonote_core/cryptonote_core.cpp`: regtest reaches version 18 at height 1 and 19
   only with `--regtest-pq` (unchanged behaviour of existing suites).
4. The parse gate (`src/pq/pq_tx.h`) is per process, not per height. Confirm that below the
   height every path refuses a version 3 transaction: `tx_pool.cpp` (NOT_ACTIVE before any
   other PQ check), `blockchain.cpp` (`pq_begin_block` false below 19, so `pq_apply_tx`
   returns NO_BLOCK and the block is invalid), `tx_verification_utils.cpp` (a PQ payment
   skips the non-input rules only to be judged by `pq_apply_tx`).
5. Deposit markers below the height: `Blockchain::pq_apply_tx` / `pq_check_tx` return OK
   with the whole fee for the miner when `pq_active` is false.
6. **Replay the existing mainnet chain** with a build of this branch (for example
   `veylorah-blockchain-import` from an export of a current node, or a fresh sync of a test
   node from the live network with `--add-exclusive-node`), and compare the top hash with
   a node of the current release. Expect an empty `pq_blocks` table and no other change.
7. `src/wallet/wallet2_pq.cpp` (`pq_require_network`) and
   `src/simplewallet/simplewallet.cpp` (`pq_available`): mainnet PQ functions need the
   daemon to report version 19; the offline case refuses.
8. Run: `unit_tests_pq`, `unit_tests`, `cargo test --release --locked` in
   `src/fcmp_pp/fcmp_pp_rust`, `tools/fcmp-vectors` and `src/pq/pq_rust`,
   `tests/pq/regtest-e2e.py`, `tests/pq/regtest-hash-rooted.py`, and CI on the branch.
9. Check `tests/data/pq/mainnet.*` against `SHA256SUMS`; they were made with
   `tools/pq-fixtures/generate.py --name mainnet --network VEYMAIN1` from VEY Lab 06 R5 and
   hold synthetic notes only.
10. Wording in release notes and on the website: "post-quantum (experimental)", never
    "quantum-proof" or "quantum-safe".
