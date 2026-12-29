# The unified test-network branch (`testnet-unified`)

One branch for the next test network. It carries three things on top of `main`:

1. the node (`veylorahd`, wallets, tools) as on `main`;
2. the FCMP++ Rust code moved from crypto-bigint 0.5.5 to **crypto-bigint 0.7.12**;
3. **post-quantum payments (experimental, testnet only)**: a second, separate pool of
   notes with hash-based proofs, with deposits from ordinary VEY, payments inside the
   pool, withdrawals back to ordinary VEY, and a wallet that does all three.

It is for the test network and for regtest. **It is not a mainnet release and must not be
tagged or packaged as one.** Nothing here has had its independent review yet; one review is
meant to cover the whole branch. Nothing in it should be described as proven secure against
quantum computers. The wording to use is "post-quantum (experimental, testnet only)".

Contents: [what is in it](#what-is-in-it) · [mainnet](#mainnet-cannot-have-it) ·
[build](#build) · [fork heights](#fork-heights) · [seed node](#launching-a-seed-node) ·
[miners](#how-miners-join) · [using PQ payments](#using-post-quantum-payments) ·
[consensus rules](#consensus-rules-added) · [withdrawals](#withdrawals) ·
[tests](#tests) · [known limits](#known-limits) · [for the reviewer](#for-the-reviewer)

## What is in it

### crypto-bigint 0.7

Brought over from `Veylorahlab/veylorah-bigint-upgrade` (branch `bigint-0.7-port`):

- crypto-bigint 0.7.12 from crates.io, without the `c-repr` patch. The in-tree 0.5.5 copy
  (`external/crypto-bigint-veylorah`) is no longer part of any build; the directory is left
  in place because release scripts and one CI job still name it. Removing it is a clean-up.
- `external/dalek-ff-group-veylorah` (0.5.0) and `external/dalek-ff-group-0.4-veylorah`
  (0.4.6): forks that differ from the published crates only in their use of crypto-bigint.
- helioselene: renamed crypto-bigint calls, and carries and borrows taken as words from
  `Limb::carrying_add` instead of through `bool`.
- `overflow-checks = false` for crypto-bigint, ctutils and cmov only, in both manifests
  (crypto-bigint 0.7 states its constant-time behaviour assumes it).
- `tools/fcmp-vectors` (byte-for-byte comparison with the 0.5.5 build),
  `tools/c-abi-check`, and the constant-time drivers in `external/checkct-0.7`.

What `main` already had and this branch keeps: the release build passes
`-C llvm-args=-x86-cmov-converter=false` to every crate of the FCMP++ library on x86
(`src/fcmp_pp/fcmp_pp_rust/CMakeLists.txt`, `.cargo/config.toml`), and `build.rs` refuses a
release build without it. The port did not have to change any of that.

Proofs are unchanged: `tools/fcmp-vectors` reports all 4,641 baseline values identical, and
every proof in the baseline still verifies.

Decisions applied here, each to be confirmed in review:

- **`red256`.** The note that came with the port said nothing calls it. That is not so:
  `red512` ends with it. Compiled on its own it turned the mask of its input's top bit
  into a branch on that bit (x86_64 `test`/`js`, aarch64 `tbnz`). It is now branch-free:
  the mask is passed through `core::hint::black_box`, so the compiler cannot see that it
  is 0 or all ones; its value, and so the arithmetic, is unchanged. `red256` is
  `pub(super)` (visible in `field::verified` only) and has its `checkct` entry point and
  driver again. Checked here with BINSEC 0.11.3 and Rust 1.97.0: `red256` is reported
  insecure on x86_64 and aarch64 before the change (one control-flow leak each) and secure
  on both after it; all 17 helioselene drivers are secure on both targets. Outputs:
  `tools/fcmp-vectors` byte-identical (4,641 values), `fcmp_pp_rust` 19 of 19, helioselene
  13 of 13. The change is inside the code Veridise verified (one `black_box` around a
  value); see item 6 of `VEYLORAH-FORK.md` in the vendored FCMP++ workspace.
- **32-bit ARM (ARMv7) is not a supported target of this branch.** crypto-bigint 0.7 uses
  64-bit limbs there, which changes the alignment of the types C holds by value; the static
  assertions in `fcmp_pp_rust` stop the build. The `cpubits="32"` override is deliberately
  not shipped.
- **Constant-time drivers in CI.** `.github/workflows/constant-time.yml` has two jobs for
  `external/checkct-0.7` on the pinned Rust 1.97.1, x86_64: one with the checker as
  published (an undecided driver is reported, not failed), one with the `movmskps` model
  that accepts no undecided driver. Results of the runs on this branch before `red256` came
  back: 67 of 68 drivers secure and one undecided (`monty_invert`) with the checker as
  published; 68 of 68 secure with the model; none insecure. There are now 69 drivers. The job for the 0.5.5 copy is removed: its drivers do not
  compile against the ported helioselene. aarch64 is not checked in CI, because the pinned
  checker cannot analyse it; the aarch64 results that came with the port are from a
  modified checker, and the `red256` results above are from the checker installed on the
  build machine (BINSEC 0.11.3 is now available there).

### Post-quantum payments (experimental, testnet only)

`src/pq/` is the module from `veylorah-bigint-upgrade` (branch `pq-testnet`); its own
description is [pq-testnet.md](pq-testnet.md). This branch wires it into the node:

| Where | What |
|---|---|
| `src/pq/pq_tx.h` | The parse gate and the deposit marker. |
| `src/cryptonote_basic/cryptonote_basic.h`, `cryptonote_format_utils.cpp` | A PQ payment is a transaction blob `03 | profile | frame`. It parses only when the gate is open; its id is the hash of the blob; its weight is its size; nothing in it can be pruned. |
| `src/hardforks/hardforks.cpp`, `cryptonote_core.cpp` | Fork version 19 on the test network (height below) and, with `--regtest-pq`, on regtest (height 2). No mainnet or stagenet entry. |
| `src/cryptonote_core/blockchain_pq.cpp`, `blockchain.cpp` | The PQ pool kept in step with the chain: block validation, block template, disconnecting blocks, start-up. |
| `src/cryptonote_core/tx_pool.cpp` | Admission of payments and deposits, conflicts by spent tag, block template. |
| `src/blockchain_db/` | LMDB table `pq_blocks`: one record per block from activation. Created on the test network and regtest only. |
| `src/rpc/` | `get_pq_info` (JSON-RPC): pool balance, note count, root, activation height. `get_pq_blocks`: what each transaction did to the pool, in chain order, for wallets. |
| `src/pq/pq_rust/src/prover/` | The wallet's half, behind the crate's `prover` feature: keys, ML-KEM-768 + X25519 note encryption, witness building and the prover, with a C interface (`veylorah_pq_wallet.h`). |
| `src/wallet/wallet2_pq.cpp`, `src/simplewallet/`, `src/wallet/wallet_rpc_server.*` | The wallet for PQ notes: `pq_address`, `pq_seed`, `pq_deposit`, `pq_balance`/`pq_scan`, `pq_send`, `pq_withdraw`, in the CLI and over wallet RPC. `--regtest` for a wallet of a regtest daemon. |
| `src/veylorah_rust/` | The one Rust static library every program links (below). |
| `tests/unit_tests/pq_node.cpp`, `pq_withdrawal.cpp`, `tests/pq/regtest-e2e.py` | Node-level tests and the end-to-end check. |

The verifier is self-tested when a testnet or regtest daemon starts (`pq::selftest()`); the
daemon refuses to start if the library would stop the process on an internal failure
instead of rejecting.

**One Rust static library.** A Rust static library carries its own copy of the Rust
standard library, and a program can hold only one. Phase 1 built the FCMP++ code and the
verifier as two static libraries and made the second one's symbols local with a
relocatable link; that worked on Linux x86_64 and native macOS, failed in four cross
builds and produced Windows programs that crashed at start-up. Now the two crates are
ordinary Rust libraries joined in `src/veylorah_rust`, which is the only static library:

- it is built by `src/fcmp_pp/fcmp_pp_rust/CMakeLists.txt` and keeps the file name
  `libfcmp_pp_rust.a`, which the packaging scripts and build records use;
- its lock file (`src/veylorah_rust/Cargo.lock`) keeps every version of the FCMP++ lock
  file; eight utility crates of the verifier's own lock file move to the FCMP++ versions
  (serde 1.0.228, zeroize 1.9.0 and the like). Plonky3 stays pinned to 0.9.0-rc.2;
- its profiles are the FCMP++ crate's with one difference: `panic = "unwind"` instead of
  `"abort"`. The verifier needs unwinding to turn a panic on a malformed frame into a
  rejection. For the FCMP++ code a panic still ends the process, at the edge of its
  `extern "C"` functions. **This is a change to how the FCMP++ code is compiled**, and the
  reviewer should confirm it: the vectors are byte-identical and the tests pass, but the
  machine code differs from `main`'s;
- the FCMP++ crate's build script still runs and still refuses an x86 release build
  without `-x86-cmov-converter=false`. The flag now applies to the PQ crate as well;
- the library also holds the wallet's half of PQ payments. The daemon calls none of it,
  and on ELF targets its link drops it (`-Wl,--gc-sections`);
  `tests/pq/daemon-has-no-prover.sh` checks that the daemon contains the verifier and no
  wallet, prover, ML-KEM, X25519 or AES-GCM code.

## Mainnet cannot have it

> **On the branch `mainnet/pq-activation` this section no longer applies.** There mainnet
> gets fork version 19 at `pq::MAINNET_PQ_ACTIVATION_HEIGHT` with its own network tag,
> and only stagenet keeps the guarantees below. See
> [mainnet-pq-activation.md](mainnet-pq-activation.md).

Each of these holds on its own.

1. **No fork entry.** The mainnet and stagenet tables end at version 18. `hardforks.cpp`
   asserts at compile time that the mainnet table has exactly 18 entries and that the PQ
   version (19) is above `MAX_HF_VERSION` (18). `pq_config.h` asserts that there is no
   mainnet or stagenet activation, tag or profile. There is no run-time switch.
2. **The parser.** A PQ payment starts with transaction version 3. The parser accepts
   version 3 only when the parse gate is open, and `pq::enable_tx_parsing()` opens it only
   for the test network and regtest. A mainnet process never opens it, so the blob fails to
   parse exactly as it did before this branch, on every path that parses a transaction
   (P2P, RPC, blocks, the wallet).
3. **`NETWORK_FORBIDDEN` on every path behind the parser.** Should a version 3
   transaction object reach them anyway: the non-input rules refuse the version (gate
   closed); `Blockchain::pq_check_tx`, `pq_apply_tx` and `pq_parse_payment` return
   `NETWORK_FORBIDDEN` before looking at anything else; the transaction pool refuses it
   whichever way it arrives, as part of a block included; `pq::pool_state` refuses every
   state change. A mainnet node has no pool object at all (`pq_permitted()` is false).
4. **The database.** The `pq_blocks` table is created only for the test network and
   regtest. A mainnet `data.mdb` never contains it.
5. **The wallet** refuses to build a deposit on mainnet and stagenet, and `pq_deposit`
   says so before connecting to anything. Every other PQ function of the wallet (keys,
   address, scan, send, withdraw) starts with the same network check.
6. **The release daemon refuses `--regtest`** (as on `main`); regtest runs only from the
   test target `veylorah_regtest_daemon`.

**Deposits on mainnet, precisely.** A deposit is an ordinary transaction with 51 marker
bytes in its extra field. Mainnet consensus is not changed by this branch, so it cannot
make such a transaction invalid in a block: there the marker means nothing, no pool exists
to be credited, and the whole declared fee belongs to the miner as for any other
transaction. What a mainnet node of this branch does is refuse to take such a transaction
into its pool or relay it (policy, not consensus), and the wallet refuses to build one.

Withdrawals are behind the same gates: a withdrawal is a PQ payment with more bytes after
it, so a mainnet process does not parse it, and every path behind the parser returns
`NETWORK_FORBIDDEN` for it as for any payment.

Tests that show it: `pq_node.mainnet_*` and `pq_withdrawal.mainnet_node_refuses_withdrawals`
(unit, on real mainnet and stagenet chain objects over LMDB) and the last part of
`tests/pq/regtest-e2e.py` (a running mainnet daemon refusing a payment, a deposit and a
withdrawal).

## Build

Dependencies as in the top-level README, plus Rust (stable, 1.85 or later; tested with
1.97.0 here and 1.93 in the cross builds). Nothing else: the relocatable link of phase 1,
and its need for `ld` and `objcopy`, is gone. Platforms are under "Known limits".

    git clone --recursive -b testnet-unified https://github.com/Veylorahlab/veylorah
    cd veylorah
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build build --target daemon simplewallet wallet_rpc_server

Binaries are in `build/bin/`. The first build fetches the Rust crates named in the three
lock files; all cargo builds are `--locked`.

Tests (add `-DBUILD_TESTS=ON` to the first command):

    cmake --build build --target unit_tests_pq veylorah_regtest_daemon
    build/tests/unit_tests/unit_tests_pq --data-dir tests/data

## Fork heights

Test network, default build:

| Height | Rule |
|---:|---|
| 2000 | miner-privacy coinbase layout |
| 2100 | v17: FCMP++/Carrot |
| 2120 | v18: FCMP++ only |
| **2200** | **v19: post-quantum payments (experimental, testnet only)** |

2200 is the default because it is the first round number after the default v18 height that
leaves the transition period clear. It is a compile-time constant:

    cmake ... -DVEYLORAH_TESTNET_PQ_HEIGHT=<height>

At two-minute blocks 2200 blocks are about three days. For a test network that should
reach everything within hours, build **every** node with a short schedule, for example

    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_CXX_FLAGS="-DVEYLORAH_TESTNET_MINER_PRIVACY_HEIGHT=60 -DVEYLORAH_TESTNET_V17_HEIGHT=120 -DVEYLORAH_TESTNET_V18_HEIGHT=140" \
      -DVEYLORAH_TESTNET_PQ_HEIGHT=200

(the 60/120/140 values are the ones the public FCMP++ test network uses). The build stops
if the PQ height does not follow the v18 height. All nodes of one network must use the same
values; a node built with other heights will fork off at the first differing height.

To carry on from an existing test-network chain instead of a new one, choose a PQ height
above that chain's current height.

Regtest: v18 at height 1. v19 follows at height 2 only when the daemon is started with
`--regtest-pq`; without it a regtest chain is what it was before, which is what the
existing regtest-based suites expect. (`--regtest` exists only in the test daemon.)

## Launching a seed node

Suggested host: `85.190.118.82`. That machine already runs other things, and this network
must not touch them, so it gets its own user, data directory and ports. Ports in use there
or reserved: 58080 to 58082 (mainnet), 58180/58181 (replay node), 48080 to 48089 (the
public FCMP++ test network), 80/443. This network uses **49080** (P2P) and **49081**
(RPC, local only).

A default build of this branch has the default test-network identity (network id ending
`...88496a88`), which differs from the public FCMP++ test network's, and no compiled-in
seed, so the two networks cannot find or accept each other.

Nothing has been deployed there by the work on this branch; this section is what to do,
not a record of what was done. Phase 2 changes nothing about ports, users or directories.
What it adds for whoever launches: every node of the network must be built from the same
commit, because withdrawals are a consensus rule from v19 on, and a node built from the
phase 1 commit would reject the first block that holds one. The daemon needs nothing new
at run time. A machine that runs a **wallet** to send or withdraw PQ notes needs about
3 GB of free memory for a minute; the seed node itself proves nothing.

On the server, with the three binaries copied to `/opt/veylorah-unified/bin`:

    sudo useradd --system --home-dir /var/lib/veylorah-unified --create-home --shell /usr/sbin/nologin veyunified
    sudo -u veyunified /opt/veylorah-unified/bin/veylorahd --testnet --non-interactive \
      --data-dir /var/lib/veylorah-unified/node \
      --log-file /var/lib/veylorah-unified/node/veylorahd.log --max-log-file-size 104857600 \
      --p2p-bind-ip 0.0.0.0 --p2p-bind-port 49080 \
      --rpc-bind-ip 127.0.0.1 --rpc-bind-port 49081 \
      --no-zmq --no-igd --out-peers 16 --in-peers 64

Open 49080/tcp in the firewall. Check it:

    curl -s http://127.0.0.1:49081/get_info | grep -E '"height"|"nettype"'
    curl -s http://127.0.0.1:49081/json_rpc -d '{"jsonrpc":"2.0","id":"0","method":"get_pq_info"}'

`get_info` must say `"nettype": "testnet"`, and `get_pq_info` must say `"permitted": true`
with the activation height the build was given. The method `get_pq_blocks`, called the
same way, lists what has happened in the pool.

A node mines only once it has synchronised with a peer, so a seed with no peers produces no
blocks. Start a second node, on the same host if need be, pointed at the seed, and let that
one mine until others join:

    sudo -u veyunified /opt/veylorah-unified/bin/veylorahd --testnet --non-interactive \
      --data-dir /var/lib/veylorah-unified/miner \
      --p2p-bind-ip 127.0.0.1 --p2p-bind-port 49090 --rpc-bind-ip 127.0.0.1 --rpc-bind-port 49091 \
      --no-zmq --no-igd --add-exclusive-node 127.0.0.1:49080 --allow-local-ip \
      --start-mining <testnet address> --mining-threads 1

For a service, use a unit modelled on `contrib/veylorah/public-testnet/deploy-testnet.sh`
(resource limits, its own unit name, nothing else restarted). That script itself is for the
public FCMP++ test network and its ports; it is not adapted for this one.

## How miners join

    ./veylorahd --testnet --data-dir ~/.veylorah-unified-testnet \
      --p2p-bind-port 49080 --rpc-bind-ip 127.0.0.1 --rpc-bind-port 49081 \
      --add-peer 85.190.118.82:49080
    # second terminal
    ./veylorah-wallet-cli --testnet --daemon-address 127.0.0.1:49081 --generate-new-wallet ~/unified-test-wallet
    #   address        -> the receive address
    # then, in the daemon:
    #   start_mining <address> 1

or start the daemon with `--start-mining <address> --mining-threads 1`. Miners must run a
build with the same fork heights as the seed. From v17 the proof of work is RandomX v2;
with external XMRig use fast mode, or the patched XMRig described in
`contrib/veylorah/public-testnet/XMRIG-LIGHT-MODE.md`.

## Using post-quantum payments

Everything here is in `veylorah-wallet-cli` on the test network (`--testnet`) and on
regtest, after activation. The same functions are in `veylorah-wallet-rpc` (`pq_create_keys`,
`pq_address`, `pq_balance` or `pq_scan`, `pq_deposit`, `pq_send`, `pq_withdraw`).

**Keys.** `pq_address` shows the wallet's PQ address, and the first time it creates the
wallet's PQ keys (it asks for the wallet password, because the keys file is rewritten).
The address is 1,280 bytes, shown as 2,560 hex characters: two digests, an ML-KEM-768 key
and an X25519 key. One address per wallet; it can be reused, and reuse cannot be seen on
the chain.

The PQ keys come from a 32-byte seed that is drawn at random and kept in the keys file.
**It is not derived from the wallet's spend key, and the wallet's 25-word seed does not
restore PQ notes.** That is deliberate: the spend key is exactly what the attacker this
pool is meant for can compute from an address. `pq_seed` shows the seed for backup;
`pq_seed restore <seed>` puts it into a wallet that has none.

**Deposit.** `pq_deposit <amount>` moves the amount out of the wallet into the pool as a
note of the wallet's own. `pq_deposit <amount> <opening>` (64 hex characters) makes a note
for whoever holds the note behind that opening, as in phase 1.

**Balance.** `pq_balance` (or `pq_scan`) reads the pool's history from the daemon and
finds the wallet's notes: its deposits, by trying its own derived openings against the
public ones; received notes, by decrypting both packets of every payment and recomputing
the commitment from what is inside, crediting a note only if the two match; spent notes,
by computing each note's tag and looking for it among the spent tags. `pq_balance detail`
lists the notes. Nothing is stored between scans.

**Send.** `pq_send <PQ address> <amount>` pays from the wallet's notes to a PQ address.
The wallet builds the witness, encrypts a note for the recipient and one for its own
change, proves, checks the finished frame with the consensus verifier and submits it. The
fee is public; the wallet pays the per-byte fee of an ordinary transaction at normal
priority for the 49 kB, four times the node's minimum and about 0.98 VEY on an idle chain. The recipient's next `pq_balance` shows the note.

**Withdraw.** `pq_withdraw <amount> [<address>]` pays the amount out of the pool to an
ordinary address, the wallet's own by default. The amount and the output are public. See
"Withdrawals" below.

**What proving costs.** Measured here, on 2 cores, one thread (the proof library's
parallel feature is off, so that the node's verifier stays single-threaded): 15 to 16
seconds a proof with the machine otherwise idle, 44 to 78 seconds while a build was using
the same cores, and 2.4 GB of memory at the peak. The lab measured about 8 seconds on a
server with parallel proving. A wallet needs about 3 GB of free memory to send or
withdraw.

**What the wallet cannot do.** A payment spends at most two notes: an amount larger than
the two largest notes together has to be gathered first by sending to oneself. A
withdrawal leaves one atomic unit in the pool as a note (the proof insists that the
payment note is not zero). Each scan reads the whole pool history again, which is fine on
a test network and would not be on a long chain. The PQ address has no checksum and no
short form.

**Without the wallet.** Frames can still be made with the lab prover through
`tools/pq-fixtures/generate.py` and submitted with `send_raw_transaction`
(`0308` | frame as hex), as in phase 1. The end-to-end check does that for its first half.
A frame whose transaction context happens to start with byte `57` is a withdrawal frame
and is refused without a descriptor; a generated frame hits that once in 256 times, and
is then simply made again.

**State:** `get_pq_info`; history: `get_pq_blocks`.

## Consensus rules added

They apply on the test network and regtest from fork version 19, and nowhere else.

*Payments.* As listed in [pq-testnet.md](pq-testnet.md): network, activation, version and
profile bytes, exact length, header, unused tags, new commitments, a root from the last 100
blocks, room in the tree, fee covered by the pool balance, the proof. A valid payment marks
its two tags spent, appends its two commitments and moves its fee from the pool balance to
the block's miner. A block with an invalid payment is invalid. Payments count towards block
weight with their size, and the ordinary block-weight limits bound how many fit.

*Deposits.* A version 2, non-coinbase transaction carries a deposit if its extra field
contains the bytes `02 31 d0 "VEYPQDEP" | opening (32) | amount (8, little endian)`; the
first occurrence counts. The search is a plain byte search: it does not depend on how the
rest of the extra field parses. The marker is a well-formed extra-nonce field, so existing
parsers step over it. For such a transaction:

- the amount must not be zero, and the transaction's declared fee must be at least the
  amount, otherwise the block is invalid;
- the pool is credited with one note, whose leaf the chain computes from the opening and
  the amount; a note that already exists, or a non-canonical opening, makes the block
  invalid;
- the miner may claim the declared fee minus the amount. The block reward check uses that,
  so the deposited amount is removed from the transparent supply by the same rule that
  bounds every coinbase.

The transaction is otherwise an ordinary FCMP++ transaction and is validated as one. The
balance it proves is inputs = outputs + declared fee, which is what makes the debit real:
the depositor's inputs pay for the amount.

*Withdrawals.* A payment whose blob is followed by a 163-byte descriptor. Rules, in the
order they are checked:

- the first byte of the frame's 24-byte transaction context is `57` if and only if a
  descriptor follows, and then the context is that byte and the first 23 bytes of
  SHA3-256("VEYPQWD1" | network tag | profile byte | descriptor). The proof covers the
  context, so it covers the descriptor;
- the descriptor's amount is not zero and not above the frame's fee;
- the transaction object shows exactly the descriptor's output; the descriptor's blinding
  factor is a canonical scalar and its commitment is blinding * G + amount * H; the
  one-time address and the commitment are valid points without torsion and the address
  is not the identity;
- then every rule of a payment, the proof last.

A valid withdrawal takes the frame's whole fee out of the pool balance, as any payment
does. The descriptor's amount becomes one ordinary output with the descriptor's one-time
address and commitment; the rest of the fee is the miner's. Nothing else changes: the
output is stored, enters the FCMP++ tree after the usual ten blocks and is spent like any
other.

*Supply.* Transparent supply falls by each deposit and rises by each payment fee and each
withdrawn amount. The pool balance is the difference and can never go below zero. It
bounds what can leave the pool; it cannot detect inflation that stays inside the pool.

*Before activation, and on a build without a v19 entry,* the marker has no meaning in a
block. The transaction pool of a testnet or regtest node refuses marked transactions until
activation.

*Persistence and reorganisation.* Each block from activation has a record in `pq_blocks`
(the tags and notes it added, the tree size, frontier, root and balance it left), written
in the same database transaction as the block. Disconnecting a block removes its record
and undoes it in memory; deeper than the 1,000 undo records kept in memory, the pool is
rebuilt from the stored records. At start-up the records are replayed and checked against
the chain; if they do not match, they are dropped and rebuilt from the blocks, verifying
every proof again.

## Withdrawals

Value leaves the pool through a withdrawal: a payment of which a public part is paid to
one ordinary output. The frame is the unchanged 49,152 bytes (44,544 for A9); what is new
travels behind it.

**How the proof binds the payout.** The statement was not changed. The lab's frame has a
24-byte "transaction context" at offset 16, which its prover fills with random bytes. The
header, context included, is hashed (SHA3-256 of bytes 0 to 2583) into eight of the 32
public values, and the public values go into the proof's transcript before any challenge
is drawn (`p3-uni-stark` 0.9.0-rc.2, `verify_with_preprocessed`: "Replay both committed
traces and the public values, then redraw the batching challenge"). So a proof made for
one context does not verify for another. That was checked in the code, not only read:
`prove_send_receive_and_spend_on` (Rust) and `pq_withdrawal.the_proof_binds_the_descriptor`
(C++) change the context of real frames, including to the context of a different
descriptor, and the verifier refuses; phase 1's every-bit test covers the same bytes.

The AIR does not constrain those eight values. The binding is the transcript's: it is as
strong as the Fiat-Shamir transformation of this proof system, which is also what stops a
proof being moved to another root, tag or fee. No AIR change was needed.

**The descriptor** (163 bytes, after the frame): amount; one-time address; amount
commitment; the commitment's blinding factor; encrypted amount; view tag; encrypted Janus
anchor; ephemeral public key. The layout is in `src/pq/pq_config.h`. The context holds a
marker byte and 184 bits of the descriptor's hash. To redirect somebody else's withdrawal
an attacker needs a second descriptor with the same 184 bits, a second-preimage search
(2^184 classically, 2^92 by Grover's algorithm). A collision between two descriptors of
one's own gains nothing. The marker byte makes a withdrawal frame unusable as a plain
payment: without it, a miner could cut the descriptor off and claim the whole fee.

**The output** is an ordinary Carrot output, not a special kind. Its amount is public, so
its commitment's blinding factor is published and the chain checks that the commitment
opens to the amount; from then on the database, the FCMP++ tree and wallets treat it like
any other output, and the transaction object carries it where a version 2 transaction
carries its outputs (`vout`, `outPk`, `ecdhInfo`, filled from the descriptor when the blob
is read and never written back). Its Carrot input context is built from the payment's
**first spent tag** in the place of the first key image. Tags are unique on the chain by
consensus, as key images are, which is what the input context needs; a tag equal to a
real key image would need a preimage of the note hash. The receiving wallet reads a
withdrawal as an equivalent version 2 prefix (`pq_withdrawal_to_received_form`): one input
whose key image is the tag, the output, and the ephemeral key as the transaction public
key. It keeps the transaction's real id.

**What the reviewer should look at here**, most important first:

1. That the transcript binding above is enough, given that the AIR itself does not use
   the header hash.
2. The 184-bit binding and the marker byte `57`.
3. The tag in the place of a key image in the Carrot input context (domain separator "R").
   A separate domain separator would be cleaner and would need the Carrot scanning code
   to take an input context instead of a key image.
4. The published blinding factor. It is a hash output, used for nothing else.
5. `pq_reset_signatures` and `pq_withdrawal_vout` in `cryptonote_basic.h`: derived fields
   on a transaction object, and the check that refuses to serialise an object whose
   output has come apart from its descriptor.
6. A withdrawal's miner fee can be anything from zero up; relay policy applies the
   ordinary per-byte minimum to the miner's part.

## Tests

Run on this branch (2 CPU cores, Linux x86_64, Rust 1.97.0):

| What | Result |
|---|---|
| `src/fcmp_pp/fcmp_pp_rust`: `cargo test --release --locked` | 19 passed (FFI, FCMP++ multisig, build guard) |
| vendored FCMP++ workspace: helioselene and ec-divisors | 20 passed |
| vendored FCMP++ workspace: FCMP++ crate with `--features multisig` | 4 passed |
| `tools/fcmp-vectors`: `cargo test --release --locked` | 2 passed: byte-identical to the 0.5.5 baseline, every baseline proof verifies |
| `src/pq/pq_rust`: `cargo test --release --locked` | 16 passed, 1 ignored (the every-bit test, about 393,000 verifications, run with the module) |
| `src/pq/pq_rust`: `cargo test --release --locked --features prover prover::` | 5 passed: keys, note encryption and its rejections, the tree against the chain's hash, requests refused before proving, and two real proofs (send, receive, spend the change with a withdrawal context) |
| `unit_tests_pq` | 44 passed (10 payment, 7 pool, 2 chain scenarios, 19 node-level, 6 withdrawal). The withdrawal tests make two proofs; the binary takes one to four minutes. |
| `tests/pq/one-rust-library.sh` | passes: one library, a call into each half, a panic contained |
| `tests/pq/daemon-has-no-prover.sh` | passes: verifier in the daemon, no wallet code; prover in the wallet |
| `tools/ct-release/run.sh native` | 10 of 10 entries reach the release library and return |
| `tests/pq/regtest-e2e.py` | 87 checks passed |
| `tests/pq/regtest-hash-rooted.py` | 20 checks passed (hash-rooted account created, paid, spends twice, restored from its seed; refusals) |
| helioselene (`cargo test --release`), after the `red256` change | 13 passed |
| `tools/ct-release/run.sh check` (BINSEC 0.11.3) | 6 of 10 entries secure, 4 undecided, none insecure |

Run again in phase 2, after the FCMP++ crate became an `rlib` as well: its own tests (19
passed) and `tools/fcmp-vectors` (2 passed, byte-identical). The full `unit_tests` suite
and the vendored workspace's tests were not run again; their rows are phase 1's. Inside
the node the FCMP++ code is now compiled with `panic = "unwind"`, and what tests that
build is `unit_tests_pq`, the end-to-end check and CI.

`core_tests` was also run: 30 of 168 pass, 138 fail while generating their test chains
("block hash wasn't found"). Unmodified `main`, built and run the same way on the same
machine, gives the same count and the same list of failing tests, so this is not a change
of this branch; it was not investigated further. CI does not reach `core_tests` on `main`
either, because `functional_tests_rpc` fails before it there.

`tests/pq/regtest-e2e.py` is the end-to-end check on running daemons. First half, with
frames from the lab prover: mine past activation, two wallet deposits, a payment, a second
spend refused in the pool and after mining, blocks disconnected and mined again, a
restart, a reorganisation onto a second node's longer chain. Second half, with two wallets
and no lab prover: both wallets create PQ keys; wallet A deposits twice to its own
address and finds both notes; A sends 4 VEY to B; B finds the note, A its change; B
withdraws 3 VEY to its transparent address; a second withdrawal of the same note is
proven by the wallet and refused by the transaction pool; the miner of the block is paid
the fee and not the 3 VEY; the mined withdrawal is refused again, and refused without its
descriptor, with another address and with another amount; the block is disconnected and
mined again; after twelve blocks B's 3 VEY are unlocked and B spends them in an ordinary
FCMP++ transaction; a restart changes nothing. Then a mainnet daemon refuses the payment,
a deposit and the withdrawal.

## Known limits

- **Platforms.** From CI, as far as its runs had got when this was written. Three
  commits matter: (a) the one Rust library, (b) withdrawals and the wallet, (c) a fix for
  a line of (b) that clang refused. Not every job of (c) had finished; where one had not,
  it says so.
  - **Linux x86_64**: works. Here, and the Arch, Debian 12, Ubuntu 22.04 and 24.04 jobs.
    On 24.04, `unit_tests_pq` (withdrawals and proving included) and
    `check_missing_rpc_methods` pass; `functional_tests_rpc` fails as it does on `main`;
    `libwallet_api_tests` see below.
  - **Windows, native (MSYS2)**: works. On (a) and on (b) it builds and 19 of its 20
    tests pass, `unit_tests_pq` among them, which on (b) proves two withdrawals in the
    process (87 s); on (c) both runs pass all 20. The programs start: the access
    violation is gone. The configure-time stop is removed. The test that failed on (a)
    and (b) is `libwallet_api_tests`, below.
  - **Windows, cross (`depends`, x86_64-w64-mingw32)**: builds, (a) and (b).
  - **32-bit x86, RISC-V 64, ARMv8 Linux (`depends`)**: build, (a) and (b). 32-bit x86
    failed at the packing step before (a).
  - **macOS, native**: (a) builds and 19 of 20 tests pass; (b) did not compile with
    clang, fixed in (c), not yet rerun.
  - **macOS cross (both), Android, FreeBSD (`depends`)**: macOS x86_64 built on (a). On
    (b) all four got past the Rust library, where they failed before (a), and stopped at
    the line clang refused; fixed in (c), not yet rerun. FreeBSD and Android have
    therefore not completed a build yet.
  - **x86_64 Linux (`depends`)**: builds, (c). It failed at the packing step before (a).
  - **Guix**: fails before building. The archive of vendored Rust dependencies has a
    pinned hash and the lock file changed; `RUST_DEPS_HASH` in `contrib/guix/guix-build`
    has to be set to the hash a Guix run prints for the final lock file, and
    `RUST_DEPS_VERSION` raised. Not done: the lock file changed again in (b).
  - **32-bit ARM**: not supported (above).
  - **`libwallet_api_tests`** fails on Windows, macOS and Ubuntu 24.04 in these runs, in
    `WalletTest2.WalletCallbackReceived` (and `WalletCallbackNewBlock` after it). It is a
    race in the test, and `main` has it: the test reads a balance as soon as a callback
    arrives, and the callback can be the confirmation of the previous test's payment,
    which the balance already counted. Unmodified `main`, built here, passed once and
    failed once in two runs with the same two balances; this branch failed in its one
    run here. Which way it falls depends on timing. It is not fixed here.
- **The PQ wallet is a test-network wallet.** One address per wallet, no checksum on the
  address, at most two notes spent per payment, a full rescan of the pool on every
  command, no record of sent payments beyond what the chain shows, no hardware wallet,
  multisig or view-only support, and nothing in the GUI wallets. Proving takes 15 seconds to
  over a minute, and 2.4 GB, here. The note encryption uses the `ml-kem` 0.2.3, `x25519-dalek`,
  `hkdf`, `sha2` and `aes-gcm` crates as published; none of them was reviewed for this
  use, and the wallet's code is not constant time.
- **The PQ seed is separate from the wallet seed** and has to be backed up separately
  (`pq_seed`). A wallet restored from its 25 words has no PQ notes until the PQ seed is
  restored as well.
- **A withdrawal is public**: amount, receiving output, and which payment it was.
- The encrypted notes in a frame are not checked by consensus. A sender can attach a note
  the receiver cannot open; the receiver then never sees the payment, and the wallet
  credits nothing it has not decrypted and recomputed.
- **The proof system's own status is "fail for release"** in the lab that made it; see
  "For the reviewer" in [pq-testnet.md](pq-testnet.md). Plonky3 is pinned to a release
  candidate.
- A payment whose root has left the 100-block window, or whose tags were spent by another
  payment, stays in the transaction pool until it expires; it is never put in a block.
- The daemon does not offer PQ payments or deposits to external block-template builders
  (`get_miner_data`), because they change what a block may pay its miner. Blocks mined by
  the daemon's own template include them.
- `get_transactions` and the pool listings show a PQ payment's fee as 0 in the generic fee
  field (the fee is in the frame) and its frame as the `extra` bytes.
- The daemon cannot build block templates on side branches (as on `main`), so the
  end-to-end check disconnects blocks with `pop_blocks` and tests a real reorganisation
  with a second node.
- **The constant-time check of the release library: 6 of 10 entries decided (all secure),
  4 undecided.** `tools/ct-release` links a C harness against the finished library
  (`libveylorah_rust.a`, x86_64 Linux) with one entry per exported function that takes a
  secret: reading scalars, reading the four blinds of a rerandomised output, and blinding
  each of them. `run.sh native` shows the entries reach the library (10 of 10). `run.sh
  check` runs BINSEC's constant-time analysis from each entry; the job "release library
  through its C interface" in `.github/workflows/constant-time.yml` does that on every
  change, and BINSEC 0.11.3 now also runs on the build machine. History:
  - run 1: every entry stopped early (allocator through `.got`, `memcpy` chosen at
    start-up). Fixed in the harness and the script;
  - run 2: `selene_scalar_from_bytes` and `selene_scalar_to_bytes` secure; the other eight
    stopped at CPUID. A CPUID model (a processor without extensions) was added;
  - run 3 (CI, 25 December): the same two secure, the eight others timed out (25 minutes
    each). Reproduced here: each getter got through the four public points of the record
    (decompression and torsion checks, about 3.3 million instructions) and then waited
    on the solver for the branch on "is the secret blind canonical". That branch compares
    the blind with `Scalar::reduce` of itself, a chain of 52-bit multiplications the
    solver does not get through;
  - now: the script models `Scalar::reduce` (it runs, and every instruction in it is
    checked, but its output is then set to its input, which is what it returns for every
    blind the harness passes: all are below 2^252, under the group order). The harness
    sets the lowest bit of every secret scalar, so a blind is never zero (the library
    rejects a zero blind through its return value, a branch on "is zero" that is public by
    design). The blinding entries get their secret scalar directly instead of through a
    getter (each getter has its own entry; some getters negate the stored value, and the
    zero test of a negated, reduced value is again beyond the solver). And the script no
    longer counts BINSEC's "secure" for a script it could not parse: it reports that
    after visiting no instruction at all, which a first version of the model hit.
  Results here (release library built with `cargo build --release --locked`, Rust 1.97.0):
  **secure**: `selene_scalar_from_bytes`, `selene_scalar_to_bytes`, `o_blind`, `i_blind`,
  `i_blind_blind`, `c_blind` (each getter: one path, about 3.36 million instructions,
  468,000 control-flow and 1,060,000 memory-access checks, under 5 seconds). **Undecided**:
  `blind_o_blind`, `blind_i_blind`, `blind_i_blind_blind`, `blind_c_blind`. None
  insecure. The CI job for this state had not run when this was written (runners queued).
  Why the four blinding entries stay undecided, and what would decide them:
  - each runs about 225 million instructions natively (the divisor for the proof: 25
    million for a one-time table, most of the rest polynomial arithmetic over the field);
    BINSEC goes through about 9,000 instructions a second on this code, so one entry
    would take about seven hours with no solver stalls at all;
  - with the release profile as shipped (`overflow-checks = true` for every crate but
    crypto-bigint, ctutils and cmov) it does stall: curve25519-dalek's field arithmetic
    and ec-divisors' scalar decomposition branch to an overflow panic after additions and
    multiplications of secret limbs and counters. The branches are never taken while the
    arithmetic stays in its bounds, but their conditions depend on the secret and the
    solver has to show they cannot be taken; it does not finish (the first such stall is
    in `FieldElement51::pow2k`). Built without overflow checks for those two crates (tried
    here, not shipped) the stalls are gone and only the length remains. Whether to build
    curve25519-dalek and ec-divisors without overflow checks, as crypto-bigint already is,
    is for review; it changes no output.
  Not covered, and not coverable by more of the same: the code paths the library takes
  on a processor with AVX2 or AVX-512; proving and signing; every target other than
  x86_64 Linux.
- The Rust tests of the vendored FCMP++ workspace under `external/` were run with 1.97.0
  because the pinned 1.97.1 could not be downloaded here.
- `external/crypto-bigint-veylorah` (0.5.5) is unused but still in the tree.
- No quantum-recoverable outputs for coins that are not in the pool:
  [pq-recovery.md](pq-recovery.md) explains why the simple version is not sound and what a
  sound one needs. The recovery itself is design only. Its prerequisite now exists on the
  test network and regtest: **hash-rooted accounts** in the wallet
  (`veylorah-wallet-cli --generate-new-wallet <file> --hash-rooted-account`), whose keys all
  come from one master secret by hashing (Carrot key derivation, `K_s = k_gi G + k_ps T`).
  They receive and spend like any account; multisig, spend and reserve proofs and
  spend-key message signatures are refused for them; the wallet RPC cannot create them
  yet; subaddresses use the pre-Carrot derivation over `K_s`. Details and what remains
  are in pq-recovery.md, "What exists now".
- curve25519-dalek is 5.1.1 (RUSTSEC-2026-0620 fixed) on branch `deps/curve25519-dalek-5`:
  the dalek-ff-group forks wrap its scalar and keep `ff`/`group` 0.13 for the FCMP++ stack,
  and the PQ wallet uses x25519-dalek 3. FCMP++ outputs are byte-identical. Details and
  checks: [DEPENDENCY-ADVISORIES.md](veylorah/DEPENDENCY-ADVISORIES.md).

## Phase 2: what was asked and what was done

| Asked | State |
|---|---|
| CI fixed on the platforms the branch broke | The cross builds that failed at the packing step no longer have that step. Per platform: "Known limits". |
| Windows start-up crash | Fixed by the one Rust library; the configure-time stop is removed. Confirmed in CI: the MSYS2 job builds and its tests pass, `unit_tests_pq` among them. Not checked under wine: there is none on the build machine, and no Rust target for Windows could be installed there. |
| Withdrawals | Done, test network and regtest only: consensus, transaction pool, block template, database and tree through the ordinary output path, wallet receive and spend, tests. See "Withdrawals". |
| PQ wallet | Done as a test-network wallet: CLI and wallet RPC, proving in the wallet, ML-KEM-768 + X25519 notes, decrypt-then-recompute on receive, withdraw, balance. Limits under "Known limits". |
| Quantum-recoverable outputs | **Recovery not built, on purpose.** [pq-recovery.md](pq-recovery.md) has a design that is sound on paper and its cost. Its prerequisite, hash-rooted accounts, is now in the wallet (test network and regtest), with `tests/pq/regtest-hash-rooted.py` (20 checks passed). |
| Constant-time check of the release library | 6 of 10 entries shown secure (the two scalar entries and the four getters), 4 undecided (the blinding entries: too long for the checker, and overflow-check branches on secret data in curve25519-dalek and ec-divisors), none insecure. Run here with BINSEC 0.11.3. See "Known limits". |
| `red256` timing | Fixed: branch-free, back in the drivers, secure on x86_64 and aarch64 here; outputs byte-identical. |
| curve25519-dalek 5.x | Evaluated, not done: incompatible with the FCMP++ stack's `ff`/`group` 0.13 (see "Known limits"). |
| Secret scan | The LLVM key fingerprint on the `ci-verify-bootstrap-downloads` branch is listed; `gitleaks git` over all branches reports no leaks. |

## For the reviewer

Open on the crypto-bigint side: the three decisions under "crypto-bigint 0.7" above
(`red256`, now a `black_box` inside the verified reduction; ARMv7; the CI jobs), and a
rerun of everything on Rust 1.97.1.

Open from the last round:

- the release-library check's two models (`Scalar::reduce` returns its input for scalars
  below 2^252; every secret scalar has its lowest bit set) and its four undecided entries,
  with the question whether curve25519-dalek and ec-divisors should be built without
  overflow checks ("Known limits");
- curve25519-dalek 5.x: which of the two ways in DEPENDENCY-ADVISORIES.md, if any;
- hash-rooted accounts: whether pre-Carrot-derived subaddresses are acceptable for the
  recovery statement or Carrot-derived ones are needed, and whether mainnet wallets
  should ever offer the account type (pq-recovery.md);
- commit a804021 ("docs: record why curve25519-dalek 5.x...") also carries the first
  version of the `tools/ct-release` models; the commit after it finishes that work.

On phase 2, before the list below: the points under "Withdrawals" above; the change of the
FCMP++ code's panic strategy under "One Rust static library"; and the wallet's half of the
PQ crate (`src/pq/pq_rust/src/prover/`), which is the lab's Python model rewritten in
Rust and has only the tests listed above behind it. `prover/joint.rs` is the lab's
`joint.rs` unchanged below its imports; `trace` in `prover/mod.rs` is the lab's `trace`.
The verifier's `configured` was split so that the wallet's prover shares everything but
the random generators with it; the verifier's side of that split is still seeded with a
constant and the prover's is seeded by the operating system.

On the node wiring, most important first:

1. The parse gate is a process-wide flag (`src/pq/pq_tx.h`). It can only be opened for the
   test network and regtest. Confirm that no mainnet code path can open it and that a
   closed gate leaves the parser exactly as on `main`.
2. A PQ payment is carried in `cryptonote::transaction` with version 3, no inputs or
   outputs, and its profile byte and frame in `extra`. Code that reads `extra` as extra
   fields must not be reached for it; the known places are guarded.
3. The deposit rule relies on the fee field. Confirm that every place that sums fees for
   the miner goes through `pq_apply_tx` (block validation, block template).
4. `pq_blocks` records are trusted at start-up after a structural check (the notes are
   appended again and the tree size, frontier and root compared). The balance in a record
   cannot be recomputed from the record alone.
5. Mainnet relay policy refuses marked transactions. That is a policy change on mainnet
   nodes of this branch, and the only one.
