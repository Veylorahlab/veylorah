# The unified test-network branch (`testnet-unified`)

One branch for the next test network. It carries three things on top of `main`:

1. the node (`veylorahd`, wallets, tools) as on `main`;
2. the FCMP++ Rust code moved from crypto-bigint 0.5.5 to **crypto-bigint 0.7.12**;
3. **post-quantum payments (experimental, testnet only)**: a second, separate pool of
   notes with hash-based proofs, with deposits from ordinary VEY.

It is for the test network and for regtest. **It is not a mainnet release and must not be
tagged or packaged as one.** Nothing here has had its independent review yet; one review is
meant to cover the whole branch. Nothing in it should be described as proven secure against
quantum computers. The wording to use is "post-quantum (experimental, testnet only)".

Contents: [what is in it](#what-is-in-it) · [mainnet](#mainnet-cannot-have-it) ·
[build](#build) · [fork heights](#fork-heights) · [seed node](#launching-a-seed-node) ·
[miners](#how-miners-join) · [using PQ payments](#using-post-quantum-payments) ·
[consensus rules](#consensus-rules-added) · [withdrawals](#withdrawals-not-in-this-branch) ·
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
  `red512` ends with it. It could therefore not be deleted without rewriting verified
  arithmetic. What is done instead: `red256` is now private to `red.rs`, so `red512` (and
  that file's tests) are its only possible callers, and its stand-alone entry in the
  `checkct` module and its driver are removed. `red512` is compiled from the same text and
  the vectors are byte-identical.
- **32-bit ARM (ARMv7) is not a supported target of this branch.** crypto-bigint 0.7 uses
  64-bit limbs there, which changes the alignment of the types C holds by value; the static
  assertions in `fcmp_pp_rust` stop the build. The `cpubits="32"` override is deliberately
  not shipped.
- **Constant-time drivers in CI.** `.github/workflows/constant-time.yml` has two jobs for
  `external/checkct-0.7` on the pinned Rust 1.97.1, x86_64: one with the checker as
  published (an undecided driver is reported, not failed), one with the `movmskps` model
  that accepts no undecided driver. Results of the runs on this branch: 67 of 68 drivers
  secure and one undecided (`monty_invert`) with the checker as published; 68 of 68 secure
  with the model; none insecure. The job for the 0.5.5 copy is removed: its drivers do not
  compile against the ported helioselene. aarch64 is not checked in CI, because the pinned
  checker cannot analyse it; the aarch64 results that came with the port are from a
  modified checker.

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
| `src/rpc/` | `get_pq_info` (JSON-RPC): pool balance, note count, root, activation height. |
| `src/wallet/`, `src/simplewallet/` | `pq_deposit` in the wallet CLI; the wallet steps over PQ payments when scanning; `--regtest` for a wallet of a regtest daemon. |
| `tests/unit_tests/pq_node.cpp`, `tests/pq/regtest-e2e.py` | Node-level tests and the end-to-end check. |

The verifier is self-tested when a testnet or regtest daemon starts (`pq::selftest()`); the
daemon refuses to start if the library would stop the process on an internal failure
instead of rejecting.

**Two Rust static libraries in one binary.** The node links `libfcmp_pp_rust.a` and
`libveylorah_pq.a`, and two Rust static libraries collide on every symbol of the Rust
runtime. So the second is packed into one relocatable object in which every symbol but
its six C functions is local (`src/pq/pq_rust/CMakeLists.txt`): with the compiler driver's
`-r` and `objcopy` on ELF and MinGW, and with `-r` and an exported-symbols list on Apple.
The verifier is built for the same Rust target as the FCMP++ library, so cross builds
follow the node. Which platforms this is confirmed on is under "Known limits".

## Mainnet cannot have it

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
   says so before connecting to anything.
6. **The release daemon refuses `--regtest`** (as on `main`); regtest runs only from the
   test target `veylorah_regtest_daemon`.

**Deposits on mainnet, precisely.** A deposit is an ordinary transaction with 51 marker
bytes in its extra field. Mainnet consensus is not changed by this branch, so it cannot
make such a transaction invalid in a block: there the marker means nothing, no pool exists
to be credited, and the whole declared fee belongs to the miner as for any other
transaction. What a mainnet node of this branch does is refuse to take such a transaction
into its pool or relay it (policy, not consensus), and the wallet refuses to build one.

Tests that show it: `pq_node.mainnet_*` (unit, on real mainnet and stagenet chain objects
over LMDB) and the last part of `tests/pq/regtest-e2e.py` (a running mainnet daemon).

## Build

Linux x86_64. Dependencies as in the top-level README, plus Rust (stable; tested with
1.97.0) and, for the PQ verifier library, `ld` and `objcopy` from binutils.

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
with the activation height the build was given.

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

There is no wallet for PQ notes yet. What exists:

**Deposit** (wallet CLI, test network and regtest, after activation):

    pq_deposit <amount> <opening as 64 hex characters> [<priority>]

It moves `<amount>` out of the wallet into the PQ pool as one note. The note belongs to
whoever knows what is behind the opening digest; the wallet does not keep it. The amount
cannot come back out (see "Withdrawals").

**Payment.** A payment is a 49,152-byte frame made by a prover. Until the wallet can prove,
frames come from the lab prover through `tools/pq-fixtures/generate.py`, which also prints
the two deposits (opening, amount) that fund the payment:

    # in an unpacked VEY-Lab-06-R5, built, with its requirements installed
    python <repo>/tools/pq-fixtures/generate.py . out/ --name demo --network VEYTEST1 \
      --amounts 3000000000000 2000000000000 4000000000000 500000000000 --fee 500000000000

(`--network SYNTH001` for regtest.) The proof is made against the tree that holds exactly
those two deposits as its first two notes, in that order, so this route works for the first
two deposits of a chain; anything later needs the wallet. Make the two deposits, each in a
block of its own, then submit the frame with `03 08` in front:

    curl -s http://127.0.0.1:49081/send_raw_transaction \
      -d "{\"tx_as_hex\":\"0308$(xxd -p -c 0 out/demo.a8)\"}"

The fee must meet the node's minimum for a transaction of 49,154 bytes (the per-byte fee
from `get_fee_estimate` times the size; about 0.24 VEY on an idle chain) and it is paid
out of the pool to the miner.

**State:** `get_pq_info`.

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

*Supply.* Transparent supply falls by each deposit and rises by each payment fee. The pool
balance is the difference and can never go below zero. It bounds what can leave the pool;
it cannot detect inflation that stays inside the pool.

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

## Withdrawals: not in this branch

Value that enters the pool can move inside it and pay fees; it cannot be paid out to a
transparent address. This is the one item of the brief that is left for the next phase.
What it needs, precisely:

1. **A public withdrawal bound by the proof.** Two routes.
   - *Change the statement:* add a public withdrawal amount to the balance equation of the
     AIR (inputs = payment + change + fee + withdrawal) with its range limbs, and the
     destination to the public values. This changes the trace, so the proof size has to be
     re-measured against the 49,152-byte frame (the A8 frame has little slack; A9 has
     none), the prover in the lab has to follow, and every saved frame has to be remade.
   - *Use what the statement already binds:* the lab's specification says the proof
     transcript takes in the SHA3-256 of header bytes 0 to 2583, which includes the
     24-byte "transaction context" at offset 16. A withdrawal could be a descriptor
     (amount, destination) carried next to the frame, with its hash in the context field,
     and the amount taken out of the public fee. No AIR change and no change to the frame
     length. It needs a decision on a 192-bit binding, a prover that sets the context
     instead of drawing it at random, and a review of exactly what the transcript covers.
     This has been read in the specification, not tested.
2. **A transparent output created by a non-coinbase transaction.** The paid-out amount has
   to appear as an output that the database, the FCMP++ tree and wallets handle: a public
   amount with the identity mask, as coinbase outputs have, but outside a coinbase. Today
   that path exists for coinbase transactions only (database, tree, lock time, wallet
   scanning), and the coinbase rules themselves are too strict to carry it there.
3. **Rules for the split** of the public value leaving the pool between the miner (fee)
   and the destination, and the matching block-template code.
4. Wallet support and tests of the same kind as for deposits.

## Tests

Run on this branch (2 CPU cores, Linux x86_64, Rust 1.97.0):

| What | Result |
|---|---|
| `src/fcmp_pp/fcmp_pp_rust`: `cargo test --release --locked` | 19 passed (FFI, FCMP++ multisig, build guard) |
| vendored FCMP++ workspace: helioselene and ec-divisors | 20 passed |
| vendored FCMP++ workspace: FCMP++ crate with `--features multisig` | 4 passed |
| `tools/fcmp-vectors`: `cargo test --release --locked` | 2 passed: byte-identical to the 0.5.5 baseline, every baseline proof verifies |
| `src/pq/pq_rust`: `cargo test --release --locked` | 16 passed, 1 ignored (the every-bit test, about 393,000 verifications, run with the module) |
| `unit_tests_pq` | 38 passed (10 payment, 7 pool, 2 chain scenarios, 19 node-level) |
| `unit_tests` (the full suite, 1,622 tests) | 1,610 pass, 6 skipped by the suite, 6 fail: the DNS and address-from-URL tests, which need a resolver this machine does not have. (Eight wallet-storage tests and `notify.works` need a private test-data directory and the `test_notifier` binary; with those they pass.) |
| `tests/pq/regtest-e2e.py` | 53 checks passed |

`core_tests` was also run: 30 of 168 pass, 138 fail while generating their test chains
("block hash wasn't found"). Unmodified `main`, built and run the same way on the same
machine, gives the same count and the same list of failing tests, so this is not a change
of this branch; it was not investigated further. CI does not reach `core_tests` on `main`
either, because `functional_tests_rpc` fails before it there.

`tests/pq/regtest-e2e.py` is the end-to-end check on running daemons: mine past
activation, two wallet deposits, a payment, a second spend refused in the pool and after
mining, blocks disconnected and mined again, a restart, a reorganisation onto a second
node's longer chain, and a mainnet daemon refusing all of it.

## Known limits

- **Platforms.** Works, confirmed by build and tests: Linux x86_64 (here, and the Arch,
  Debian 12 and Ubuntu 22.04 CI builds) and macOS native (CI "macOS (brew)": build and all
  20 tests, `unit_tests_pq` among them).
  **Windows does not work.** A MinGW build (CI "Windows (MSYS2)") compiles and links, but
  every executable that contains the verifier stops with an access violation as it starts,
  so the build now stops at configuration with a message instead. The likely answers are
  to ship the verifier as a DLL on Windows or to build both Rust crates into one static
  library; neither is done. MSVC is not a toolchain this tree builds with.
  The cross builds used for release packages (`depends`) are not all confirmed: RISC-V and
  ARMv8 Linux have built; x86_64 Linux, 32-bit x86, Android and the macOS cross builds each
  failed at the packing step and have fixes pushed whose CI runs had not finished when
  this was written; FreeBSD has no fix (the linker there aborts on the relocatable link).
  32-bit ARM is not supported (above).
- **No withdrawals** (above). Test coins put into the pool stay there.
- **No PQ wallet.** No keys, no proving, no scanning of encrypted notes. `pq_deposit` and
  the lab prover are the only ways in. The encrypted notes in a frame are not checked by
  consensus.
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
- The constant-time check was not run against the built release library
  (`libfcmp_pp_rust.a` as the node links it): there is no BINSEC on the build machine, and
  the checker works on small stand-alone drivers, not on a library with a C interface. Only
  the drivers have results. Checking the library itself needs a harness that calls its
  entry points with secret inputs marked, and is still to do.
- The Rust tests of the vendored FCMP++ workspace under `external/` were run with 1.97.0
  because the pinned 1.97.1 could not be downloaded here.
- `external/crypto-bigint-veylorah` (0.5.5) is unused but still in the tree.
- No quantum-recoverable outputs for coins that are not in the pool:
  [pq-recovery.md](pq-recovery.md) explains why the simple version is not sound and what a
  sound one needs. Design only.

## Asked for later and not in this branch

These were added to the brief after the work above was under way. None of them is done,
and each is more than can be added safely as an afterthought to a branch that is to be
reviewed once:

- **Withdrawals** with a public output in the statement (above: what it needs).
- **A wallet for PQ notes**: keys, proving in the wallet (the lab's prover builds its
  witness in a Python model, which would have to be rewritten), ML-KEM-768 and X25519
  notes, scanning with decrypt-then-check, withdraw, balance. `pq_deposit` is the only
  wallet command.
- **Quantum-recoverable outputs** as code: [pq-recovery.md](pq-recovery.md) is the design
  note, and explains why the simple form was not built.
- **The constant-time check of the release library itself** (under "Known limits").

## For the reviewer

Open on the crypto-bigint side: the three decisions under "crypto-bigint 0.7" above
(`red256`, ARMv7, the CI jobs), the constant-time check of the release library itself, and
a rerun of everything on Rust 1.97.1.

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
