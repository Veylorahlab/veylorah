# Rust dependency advisories (cargo-audit, RustSec database of 30 Nov 2026)

Two lockfiles exist. Only the first one builds the node and wallets.

## `src/fcmp_pp/fcmp_pp_rust/Cargo.lock` (shipped: linked into veylorahd and the wallets)

Unchanged by this review (sha256 `16e3dc812253b01a05153501bf09e6747a5b8331a87e6cefc2752e49390299b0`).

| Advisory | Crate | Status |
|---|---|---|
| RUSTSEC-2026-0620 | curve25519-dalek 4.1.3 (AVX-512 backend) | Fixed (December 2026): curve25519-dalek 5.1.1, see the last section. The build rules that kept the affected backend out (stable compiler only; serial backend in the sanitizer build) are kept. |
| RUSTSEC-2026-0387 | crypto-bigint 0.5.5 (timing variability) | NOT reported by cargo-audit for this lockfile, because the crate is an in-tree copy (external/crypto-bigint-veylorah, from kayabaNerve/crypto-bigint c-repr, based on 0.5.5) and cargo-audit only matches registry crates. Tracked in external/crypto-bigint-veylorah/VEYLORAH-FORK.md, with constant-time checks in its checkct/. Treat as potentially applicable to operations on secret values (proving and signing in the wallet). Verification of public data in the node is not a timing concern. Fix needs crypto-bigint 0.7.6, a cryptographic major upgrade of consensus-critical arithmetic: separate review, with known-answer tests, before any change. |

No rustls, rustls-webpki, webpki-roots or tokio in this lockfile.

## `external/monero-oxide-veylorah/Cargo.lock` (library workspace: development and test tooling)

Not used to build Veylorah. rustls, rustls-webpki, webpki-roots and tokio are reached only through
`monero-simple-request-rpc` / `simple-request` (an RPC client crate), `monero-oxide-verify-chain`
(a test tool) and dev-dependencies of `monero-wallet`.

| Before | After |
|---|---|
| 8 vulnerabilities, 1 warning | 2 vulnerabilities, 0 warnings |

Updated (semver-compatible): rustls 0.23.42 -> 0.23.46, rustls-webpki 0.103.13 -> 0.103.17,
webpki-roots 1.0.9 -> 1.0.12, tokio 1.53.1 -> 1.54.1 (clears RUSTSEC-2026-0285, -0348, -0346,
-0349, -0382, -0381 and the tokio warning RUSTSEC-2026-0386). `AsyncFd` is not used anywhere in
this repository's Rust sources. `cargo check --locked -p monero-simple-request-rpc -p simple-request` passes.

Remaining: RUSTSEC-2026-0387 (crypto-bigint), as above. RUSTSEC-2026-0620 is fixed (last section).

## RUSTSEC-2026-0620 (curve25519-dalek): fixed by curve25519-dalek 5.1.1

Branch `deps/curve25519-dalek-5`, December 2026. Every lock file that builds the node, the
wallets or their tests now has curve25519-dalek 5.1.1 (the advisory lists `>= 5.1.0` as
patched) and no 4.x: `src/veylorah_rust`, `src/fcmp_pp/fcmp_pp_rust`, `src/pq/pq_rust`,
`tools/fcmp-vectors`, `external/monero-oxide-veylorah` and `external/checkct-0.7/checkct`.
cargo-audit (0.23.0, RustSec database of 23 Dec 2026) no longer reports RUSTSEC-2026-0620 for
any of the four lock files the security-audit workflow scans.

One lock file still names 4.1.3: `external/crypto-bigint-veylorah/checkct`, the drivers of the
old crypto-bigint 0.5.5 copy. Nothing builds it any more (its CI job was removed with the move
to crypto-bigint 0.7), and it uses the published dalek-ff-group 0.5.0, which pins
curve25519-dalek below 4.2, with crypto-bigint patched to the 0.5.5 copy, so it cannot take the
forks. It is left as it was.

Why it was not a version bump: curve25519-dalek 5 implements `ff`/`group` 0.14 (with
`digest` 0.11, `rand_core` 0.10, Rust 1.85), while ciphersuite 0.4.2, modular-frost 0.11.1,
dkg 0.6.1 and every vendored FCMP++ crate use 0.13. dalek-ff-group 0.5 re-exported
curve25519-dalek's `Scalar` and relied on its 0.13 implementation.

What was done (the second of the two ways described before):

- Both dalek-ff-group forks implement the 0.13 traits themselves. In the 0.5 fork `Scalar` and
  `RistrettoPoint` are now `#[repr(transparent)]` wrappers, like `EdwardsPoint` already was;
  the 0.4 fork already wrapped and now writes the definitions out instead of delegating.
  The definitions are curve25519-dalek 4.1.3's, and the 0.5 fork's `Scalar` keeps
  curve25519-dalek 4.1's inherent API, so the crates above compile unchanged. Details in each
  fork's `VEYLORAH-FORK.md`.
- The vendored workspace asks for 5.1.1 everywhere. Of the crates the programs link only the
  ed25519 crate's manifest changes. Test and tooling crates: one renamed function
  (`batch_invert` -> `invert_batch_alloc`) and the CLSAG multisig code (not used here),
  item 7 of its `VEYLORAH-FORK.md`.
- `src/pq/pq_rust`: x25519-dalek 2.0.1 (which requires curve25519-dalek 4) -> 3.0.0. Same
  X25519 arithmetic; the ephemeral secret of a sent note is built from 32 bytes of the
  operating system's generator, which is what `random_from_rng` does, because x25519-dalek 3
  takes a rand_core 0.10 generator there.
- AVX-512: curve25519-dalek 5.1.1 compiles its AVX-512 backend on a stable compiler only for a
  target that enables `avx512ifma` and `avx512vl`; no release target does, and the backend is
  fixed in 5.1 anyway. The release library contains no curve25519-dalek AVX-512 code; its only
  AVX-512 code is Plonky3's Keccak (runtime-selected), as before (760 `zmm`/opmask
  instructions in `libveylorah_rust.a`, before and after).

Checks (2 CPU cores, Linux x86_64, Rust 1.97.0), all against `testnet-unified` at a805b5c:

| Check | Result |
|---|---|
| `tools/fcmp-vectors` | all 4,641 values byte-identical to `baseline-0.5.5.txt`; every baseline proof verifies (2 passed) |
| `src/fcmp_pp/fcmp_pp_rust` tests | 19 passed |
| vendored workspace: helioselene and ec-divisors / FCMP++ crate with `multisig` | 20 passed / 4 passed |
| vendored workspace: CLSAG (with multisig), bulletproofs, MLSAG, Borromean, ed25519, primitives, top-level library | all passed |
| both dalek-ff-group forks (`ff-group-tests`, FROST hash vectors) | 7 and 5 passed |
| `src/pq/pq_rust` | 16 passed, 1 ignored; with `prover`: 5 passed |
| `tools/c-abi-check` (x86_64) | identical to `expected-64-bit-little-endian.txt` |
| existing wallets | wallets made by the previous build (ordinary test network and mainnet, hash-rooted created and restored, with PQ keys) open with the new build and print the same seed, keys, addresses, subaddresses, PQ seed and PQ address |
| `unit_tests` `wallet_key_vectors` (new) | 3 passed: keys and addresses of those seeds fixed to the previous build's output |
| PQ notes across builds | a note made by the previous build opens with the new one and the other way round; addresses, deposit openings and spent tags identical |
| `unit_tests` | 1,620 passed, 6 skipped, 6 failed (`AddressFromURL.*`, `DNSResolver.*`: no DNS here); `testnet-unified` gives the same set apart from the 3 new tests. Run with a data directory that is not group-writable (the wallet refuses to store into one) and with `test_notifier` built |
| `unit_tests_pq` | 44 passed |
| `tests/pq/regtest-e2e.py` | 87 checks passed |
| `tests/pq/regtest-hash-rooted.py` (regtest send and receive) | 20 checks passed |

GitHub Actions on the branch, compared with `testnet-unified` at a805b5c:

| Workflow | Branch | testnet-unified |
|---|---|---|
| ci/gh-actions/depends (9 targets) | all pass | all pass |
| ci/gh-actions/guix (8 hosts), with the new `RUST_DEPS_HASH` | all pass | all pass |
| ci/gh-actions/cli | all pass except Ubuntu 24.04 (tests): `functional_tests_rpc`, the same 14 of 19 failing; `unit_tests`, `unit_tests_pq`, `libwallet_api_tests` and the rest pass | the same |
| Constant-time: cargo-checkct drivers (both jobs) | pass | pass |
| Constant-time: release library | job passes; 2 of 10 entries shown secure, 8 undecided, none insecure | job passes; 6 secure, 4 undecided, none insecure |
| Security audit: cargo-audit | fails (advisories still open, as above) | fails |

The release-library result is weaker than before. The four blinding getters (`o_blind`,
`i_blind`, `i_blind_blind`, `c_blind`) were shown secure on testnet-unified (about 6.5
minutes each locally); with curve25519-dalek 5.1.1 BINSEC no longer decides them within the
1500-second limit. It finds no leak. What was established:

- The getters run the same machine code length as before (about 1.55 million instructions
  each, measured natively).
- On testnet-unified BINSEC settles every check of `o_blind` by simplification alone (zero
  solver queries, 3.36 million instructions). With curve25519-dalek 5.1.1 the checks start to
  need the solver while the four public points are decoded, inside the scalar multiplication
  of the subgroup check, which only handles public data: 1,577 queries in the first 133,000
  instructions, every one answered "unsat" (no dependence on the secret), at 0.42 seconds
  each. At that rate the entry needs hours, not minutes.
- Neither restoring curve25519-dalek 4.1.3's form of scalar subtraction (in a scratch copy)
  nor building `from_canonical_bytes` without `CtOption::map` changed this.

Until the getters are shown secure again, this is a loss of evidence, not a known leak.

No consensus rule changes. Mainnet behaviour is unchanged: the FCMP++ results are the same
bytes, and post-quantum payments remain refused outside the test network and regtest.

## Further tests of the release library: Valgrind, dudect, machine code, differential

Four tests added beside BINSEC, run on the branch and on `testnet-unified` (curve25519-dalek
4.1.3) with the release `libveylorah_rust.a` of each (`cargo build --release --locked`,
Rust 1.97.0, 2 CPU cores). None changes library code.

**Valgrind taint test** (`tools/ct-valgrind`, ctgrind style). The ten entries of
`tools/ct-release/harness.c` run under memcheck with the secret bytes marked undefined, on 12
edge values and 1,000 random secrets each (blinders: 100 here, 250 in CI), under the harness's
assumption (below 2^252, lowest bit set). Memcheck reports every conditional jump on a
secret-derived value, even one whose direction is fixed, so `classify.py` sorts the reports
from the machine code: *guard* (one side calls a Rust panic function: an overflow check of the
release profile's `overflow-checks = true`; never taken, and if taken the process aborts),
*decision* (the library rejecting a non-canonical scalar, a zero scalar or the identity point:
the outcome is the public return status and the assumption fixes it) and *leak* (anything
else, or any memory address computed from a secret). A leak fails. The positive control (one
branch and one table index on a secret) is caught on both trees.

| Entry | dalek 5.1.1 | dalek 4.1.3 |
|---|---|---|
| `o_blind`, `i_blind`, `i_blind_blind`, `c_blind` | no leak; 1 decision (canonical check in `read_F`), 5 guards (4 in `Scalar52::sub`, 1 in `Scalar::conditional_select`) | no leak; the same decision, 4 guards (`Scalar52::sub`) |
| `selene_scalar_from_bytes`, `_to_bytes` | no leak; 1 decision | the same |
| the four blinders | no leak; 2 decisions (zero scalar, identity point), 99 guards | no leak; 2 decisions, 78 guards |

No secret-dependent memory address anywhere.

**dudect timing test** (`tools/ct-dudect`, dudect.h vendored unchanged, MIT). Fixed secret
(the scalar 1) against a fresh random secret, interleaved at random; Welch's t-test over
dudect's raw, cropped and second-order tests; fails at max |t| >= 4.5. 10,098,889
measurements per getter. Positive controls: an early-exit comparison (|t| about 1,300 to
1,800 after 1.1 million) and `o_blind` plus eight extra stores on one secret bit (|t| 17 to
20 after 4.1 million) are caught.

| Getter | dalek 5.1.1, here | dalek 4.1.3, here | dalek 5.1.1, CI |
|---|---|---|---|
| `o_blind` | 2.21 | 1.14 | 1.73 |
| `i_blind` | 1.52 | 1.61 | 1.19 |
| `i_blind_blind` | 1.97 | 1.58 | 1.77 |
| `c_blind` | 1.71 | 1.60 | 2.45 |

**Machine-code review** (`docs/veylorah/ct-review/`, listings by `tools/ct-review/annotate.py`).
Every function a getter runs on its secret (export, `RerandomizedOutput::read`, `read_F`,
`Scalar::reduce`, `Scalar52::sub`, `[u8]::ct_eq`, `Scalar` negation, `conditional_select`),
both builds: 24 (dalek 5) / 23 (dalek 4) conditional jumps, of which only the guards and the
one decision above depend on the secret; 8 indirect branches, all with fixed targets
(`memcpy`, `subtle::black_box`) except one through the error object's vtable on the
rejection path; no indexed memory operand at all; 77 to 121 carry/mask instructions (`adc`, `sbb`,
`setcc`). The subtraction differs only in how the add-back mask is made: dalek 4 by `sar` of
the borrow through a volatile stack copy, dalek 5 by `neg` of a `Choice` that passed through
`subtle::black_box` (`scalar-sub-dalek4-vs-5.txt`). Verdict: no secret-dependent branch,
indirect branch or address in the getters on either build, apart from overflow-check guards
that are never taken (five on dalek 5, four on dalek 4).

What this adds to the BINSEC result above: the undecided getters run code with no leak found
by any of three independent methods; the extra guard in `conditional_select` and the guards in
`Scalar52::sub` are the kind of condition the solver has to prove constant, which fits the
slower BINSEC runs. It is not a proof for all secrets.

**Differential test** (`tools/ct-diff`). The same program, built against each library, calls
the exported FCMP++ and post-quantum C functions on 23 edge values (0, 1, 2, l-1, l, l+1,
2^252 and neighbours, p-1, p, p+1, 2^255, all-0xff, non-canonical encodings, the identity with
the sign bit) and inputs from fixed per-function seeds, and writes every return code and output
byte (outputs pre-filled with 0xa5) to one file per function:

| Function | Calls | Result |
|---|---|---|
| `selene_scalar_from_bytes` + `_to_bytes` | 1,000,023 | identical |
| `helios_point_from_bytes` / `selene_point_from_bytes` + `_to_bytes` | 1,000,023 each | identical |
| `helios_point_to_selene_scalar`, `selene_point_to_helios_scalar` | 1,000,023 each | identical |
| `o_blind`, `i_blind`, `i_blind_blind`, `c_blind` (about a quarter of records valid) | 1,000,023 each | identical |
| `hash_grow_selene`, `hash_grow_helios` | 1,000,023 each | identical |
| `membership_proof_size`, `fcmp_pp_proof_size` (1..1000 inputs x 1..1000 layers) | 1,000,000 | identical |
| PQ: `vey_pq_tree_parent`, `_note_leaf`, `_withdrawal_context`, `_wallet_address`, `_wallet_deposit`, `_wallet_tag`, `_wallet_receive` (random packets: X25519 and ML-KEM run, then refused), `_wallet_root` | 1,000,023 each | identical |
| `blind_o_blind`, `blind_i_blind`, `blind_i_blind_blind`, `blind_c_blind` (about 20 ms a call) | 20,023 each | identical |

20,080,529 calls per build; 2.46 GB of output per build, every file equal under `cmp` and
sha256 (hashes in the run's log).

The blinders return opaque objects, so only their return codes are compared. Given a
non-canonical scalar (l, l with the top bit set, all-0xff) every blinder aborted the process in
both builds, at the same place (`.expect`/`.unwrap` in the fcmps and divisors crates); the
wallet only passes them canonical blinds from the getters. Fixed in the FFI layer since: see
the next section. `tools/fcmp-vectors` re-run on both trees: 4,641 values each, identical to each other and to `baseline-0.5.5.txt` (sha256 `49dfa889...004879`); its baseline test passes (2 passed).

CI: `.github/workflows/constant-time-extra.yml`, run
[52221784284](https://github.com/Veylorahlab/veylorah/actions/runs/52221784284) on 4affe3f:
all six jobs pass.

## Hostile input at the C interface: fixed

Found by the differential test above and by a new abort test (`tools/ct-diff/fuzz.sh`), which
calls every function of the differential set on unfiltered edge values and random bytes in a
child process and reports each input that ends the process. Before the fix, on the dalek 5
release library (the dalek 4 one behaves the same), two groups of exports aborted the whole
process on input a well-behaved caller never passes; every other export of the set returned
normally on every input tried.

- The four blinders (`blind_o_blind`, `blind_i_blind`, `blind_i_blind_blind`, `blind_c_blind`)
  read the Ed25519 scalar they are given without checking it. Any 32 bytes at or above l
  aborted: l itself is zero modulo l, so the scalar multiplication gives the identity and
  fcmps panics (`blinds.rs:30`, `to_xy(..).expect`); larger values (p - 1, l with the top bit
  set, all-0xff) break the scalar decomposition and the divisor's interpolation panics
  (divisors `lib.rs:555`, `.unwrap()`). A panic cannot leave an `extern "C"` function.
- `membership_proof_size` and `fcmp_pp_proof_size` aborted for zero layers (`layers - 1`
  underflows under the release profile's overflow checks) and for large arguments (the
  products overflow). The C++ callers already reject anything outside 1..=128 inputs and
  1..=12 layers before calling (`membership_proof_len` in `fcmp_pp_types.cpp`, the
  serialisation in `rctTypes.h`), so no transaction could reach it.

The fix is in `src/fcmp_pp/fcmp_pp_rust/src/lib.rs` only; no vendored crate changes.

- Blinders: new `blind_input_scalar` checks the scalar with `Scalar::from_repr` (curve25519-dalek's
  `from_canonical_bytes`: top bit and `reduce` comparison, a `CtOption`) and replaces a
  non-canonical one by zero with `CtOption::unwrap_or`, a constant-time selection. Zero is
  already rejected by `ScalarDecomposition::new`, so every unusable scalar ends in that one
  existing public decision and the blinder's existing return -2 ("scalar rejected"); nothing
  is written to the output. A null scalar pointer now returns -1, as a null output pointer
  already did (it used to be dereferenced). A canonical scalar is passed on unchanged, so a
  valid call does exactly what it did before; no new branch on the secret.
- Proof sizes: return 0 if either argument is 0 or above `PROOF_SIZE_MAX_ARGUMENT` (2^16 on
  64-bit targets, 2^10 on 32-bit; the largest intermediate value is then below 2^41 or
  2^29). Every size the protocol uses is unchanged.
- `fcmp++.h`: comments on the blinders' return values and the proof sizes' range. No
  declaration changes; `tools/c-abi-check` output is identical to
  `expected-64-bit-little-endian.txt`, which is unchanged.

Checks after the fix (release library, Rust 1.97.0, 2 CPU cores):

| Check | Result |
|---|---|
| `src/fcmp_pp/fcmp_pp_rust` tests | 26 passed: the 19 before and 7 new (`hostile_input_tests.rs`: each blinder returns -2 for 74 non-canonical values and for zero, -1 for null pointers, 0 for canonical ones; the check keeps canonical scalars bit for bit and zeroes the rest; proof sizes 0 out of range; every in-range pair from 1..=64 and the powers of two to 2^16 and their neighbours computes without overflow and equals the upstream value) |
| `tools/ct-diff` against dalek 4 (`testnet-unified` at a805b5c) | every output identical (24 files, 20,080,529 calls); each output's sha256 is also the same as the dalek 5 library's before the fix; the three non-canonical scalars now return -2 in every blinder, where the dalek 4 library and the dalek 5 library before the fix abort |
| `tools/ct-diff/fuzz.sh` (100,000 inputs a function; blinders 2,000; two wallet functions 10,000) | no input ends the process (29 functions). The library before the fix: every blinder and both proof-size functions end it 8 times within their first 20 calls (the test stops a function at 8); no other function does |
| `tools/ct-valgrind` (getters 1,000 secrets, blinders 100) | no leak. Blinders: the same 2 decisions; 104 guards instead of 99, the 5 added being those of the canonical check, the same 5 the getters have (`Scalar52::sub`, `Scalar::conditional_select`) |
| `tools/ct-dudect`, getters, 1,099,879 measurements each | max \|t\| 1.85, 1.18, 2.49, 1.37 (limit 4.5); controls caught |
| `tools/ct-dudect`, blinders (now supported, batches of 2,000) | 31,824 measurements each: max \|t\| 1.86, 0.73, 2.00, 2.67 (a short run: enough for gross timing differences only) |
| `tools/fcmp-vectors` | 4,641 values identical to `baseline-0.5.5.txt`; 2 passed |
| `unit_tests_pq` | 44 passed |
| `unit_tests` `wallet_key_vectors` | 3 passed |

