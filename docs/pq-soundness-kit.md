# Post-quantum soundness kit

For the external reviewer, before post-quantum payments are activated on mainnet
(`pq::MAINNET_PQ_ACTIVATION_HEIGHT`, see [mainnet-pq-activation.md](mainnet-pq-activation.md)).
It is a set of tests, scripts and a CI workflow that try to break the post-quantum payment
proof (the A8 profile, and the experimental A9) from every side the lab left open, so that
the reviewer can run them, read the results, and cross-check them with their own judgement.

A soundness hole is a way to get a payment accepted that the rules do not allow: spending a
note that is not yours or not in the tree, creating value, spending twice, or moving a proof
to another root, fee, context or network. On mainnet that is theft or inflation.

The kit answers the five open points of the lab (listed in
[pq-testnet.md](pq-testnet.md), "Decisions and known weak points", item 1):

1. the security level assumed for the shared commitment in `joint.rs`;
2. zero knowledge;
3. the incomplete negative (forgery) suite;
4. portability: a panic inside the proof library is treated as an invalid proof; could nodes
   disagree?
5. Plonky3 is pinned to a release candidate.

Section 12 maps each point to the evidence and to what still needs the reviewer's own
judgement. A separate written analysis of points 1 and 2,
[pq-crypto-analysis.md](pq-crypto-analysis.md), sets out the cryptographic argument; this
kit tests, it does not prove.

**Result: no soundness or consensus problem found** (sections 5 and 13). The most material
caveat is not a bug: the quoted security figures are classical. A8 has about **108 bits
proven classical soundness** (107.6 with only peer-reviewed theorems) and about **54 bits
against a quantum attacker** (generic estimate), A9 about 100 and 50
([pq-crypto-analysis.md](pq-crypto-analysis.md), sections 0 and 3.4; recomputed by this kit
in section 7).

## 1. What this kit can and cannot tell you

**It can find holes. It cannot prove there are none.**

- Every check tries a large but finite number of wrong things and checks that each is
  refused. A hole of a kind nobody thought of is not found.
- The proof system itself (Plonky3 0.9.0-rc.2: FRI, the hiding commitment, the Fiat-Shamir
  transcript) is used, not re-derived. The kit tests it from the outside and recomputes its
  security level from the configured parameters.
- The zero-knowledge tests are sanity tests. They can show that hiding is switched on and
  that nothing obvious leaks; they cannot show that the proof is zero knowledge.
- The parts marked **analysis for the reviewer** (sections 7 to 9) state what must hold and
  why the kit's authors think it does. They are not proofs.

If the kit reports a FAIL, treat it as a possible way to forge until it has been explained.

## 2. What is in the kit

All paths are from the repository root. The Rust tests live in `contrib/pq-soundness/kit/`
and are compiled into the tests of the verifier crate (`src/pq/pq_rust`, feature `prover`)
through one `#[cfg(test)] #[path = ...] mod soundness_kit;` line in
`src/pq/pq_rust/src/prover/mod.rs`. That line is the only change outside
`contrib/pq-soundness/`; it is test-only, so the library, the node and every release build
are byte-for-byte unchanged. No verifier, constraint, codec or prover code was changed.

| Step | Check | Where | Looks for |
|---|---|---|---|
| existing-suite | The crate's own tests (full mode: every bit of one frame, 393,216 verifications) | `src/pq/pq_rust/src/tests.rs` | regressions |
| honest | The kit's witnesses are what the wallet builds; honest proofs verify | `kit/mod.rs` `kit_honest_witnesses` | a kit that tests something else |
| trace-mutation | Every cell of three real witnesses (1024 x 36) changed by +1, -1, +2^16, random | `kit/mutation.rs` `kit_trace_mutation`, `expected-free-cells.txt` | a cell no constraint reads that carries the statement |
| local-uniqueness | Rank of the constraints' derivatives over every block of 2 rows (full: and every 12-row slot) | `kit_local_uniqueness` | a second witness: a direction in which constrained cells move together unnoticed |
| second-witness | Pairs of cells that break the same constraints, solved together exactly | `kit_second_witness` | a second witness (non-linear pairs) |
| constraint-removal | For every constraint: would the kit notice if it were missing? Variants with one constraint removed are built, and one is proven | `kit_constraint_removal` | a kit that would not notice a missing constraint |
| mutated-proofs | Changed witnesses really proven (no constraint check) and given to the real verifier | `kit_mutated_proofs` | a bad witness that the verifier accepts |
| forgery-proofs | 18 forged payments, one invalid element each, really proven, on both profiles in full mode | `kit/forgery.rs` `kit_forgery_proofs` | forgery accepted |
| forgery-frames | Saved frames with one element changed or misplaced; re-spend | `kit_forgery_frames` | forgery accepted |
| withdrawal | Withdrawal descriptor mismatch | `kit_forgery_withdrawal` | a frame that fits two descriptors |
| binding-bytes | Every byte of every header field, length prefix, proof and padding of the saved frames | `kit/binding.rs` | a byte not bound |
| binding-words | Every 8-byte word of the decoded proof changed and re-encoded canonically | `kit_binding_words` | a proof value the verifier does not check |
| binding-splice | Each part of one valid proof taken from another valid proof | `kit_binding_splice` | parts that are not bound together |
| binding-cross | Every saved frame under every network tag and profile | `kit_binding_cross` | replay across networks or profiles |
| proof-shapes | 63 shape changes of real proofs (lengths of every list, caps, degree) | `kit/shapes.rs` | a panic path; a wrong shape accepted |
| zk-structure, zk-sanity | Hiding switched on everywhere; fresh proofs share nothing | `kit/zk.rs` | hiding off; obvious leaks |
| security | Soundness bits recomputed from the parameters, compared with the library's calculator | `kit/params.rs`, `security_params.py` | a level below the claim |
| plonky3 | Exact pin, checksums, upstream commit, releases on crates.io, diff to the nearest release | `plonky3_pin.sh` | an unexpected library |
| fuzz | cargo-fuzz: proof decoder, verifier on arbitrary bytes, verifier on edited honest frames | `fuzz.sh`, `fuzz/` | crash, panic, forgery |
| determinism | Every corpus replayed under other builds, one thread, another order, small stack, memory cap | `determinism.sh`, `harness/` (`pq-verdict`) | nodes that could disagree |
| all | Runner, one table | `run-all.sh` | |

Every case the tests refuse is also written to a negative corpus
(`pq-soundness-results/corpus/`, one file per case: profile byte, network tag, frame), which
the determinism step replays.

## 3. Running it, step by step

Everything runs on a Linux machine (the reference is Ubuntu 24.04, 2 cores, 8 GB) in the
root of a checkout of the branch to review. Each command is run in that shell.

1. Install the tools (once). In the shell, from any directory:

       sudo apt-get install -y build-essential git curl python3

2. Install Rust 1.97.0 (once):

       curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh -s -- -y --default-toolchain 1.97.0

3. Load it into the shell:

       . "$HOME/.cargo/env"

4. For fuzzing, nightly Rust and cargo-fuzz (once; the quick run skips fuzzing without them):

       rustup toolchain install nightly --profile minimal

5. Then:

       cargo install --locked cargo-fuzz@0.13.2

6. Go to the repository root:

       cd veylorah

7. The quick run (about 40 minutes on 2 cores; most of it is proving forged payments):

       contrib/pq-soundness/run-all.sh quick

   It prints one table and writes `pq-soundness-results/` (`summary.txt`, one log per step,
   the corpus, `free-cells.txt`, `forgery.txt`, `panic-paths.txt`, `security.json`,
   `plonky3.txt`, `determinism/`).

8. The complete run. On one machine it takes days (A9 proofs take about 4 minutes each,
   fuzzing 8 hours per target); the workflow in section 4 splits it. To run it locally:

       contrib/pq-soundness/run-all.sh full

9. Single steps, for example only the forgery suite on the second of two shards:

       PQKIT_MODE=full PQKIT_SHARD=1/2 SKIP="..." contrib/pq-soundness/run-all.sh full

   or one Rust test directly (from `src/pq/pq_rust`):

       cargo test --release --locked --features prover --lib prover::soundness_kit::forgery::kit_forgery_proofs -- --ignored --exact --nocapture

The kit must run in release: a debug build of the proof library checks the constraints
before proving, so forged witnesses would never become proofs.

## 4. The CI workflow

`.github/workflows/pq-soundness.yml` ("Post-quantum soundness kit") runs `run-all.sh full`
split over parallel jobs on `ubuntu-24.04`, each under GitHub's 6-hour limit, with the
repository's pinned actions:

| Job | What |
|---|---|
| core | every step that is not split below |
| split (9 jobs) | forgery proofs (2 shards), mutated proofs (4), local uniqueness (2), binding of every byte (1) |
| fuzz (6 jobs) | 3 targets x 2 runs of 4 hours: 8 hours per target |
| determinism | all corpora of all jobs replayed and compared |
| summary | one table (job summary and artifact `pq-soundness-summary`) |

Run it again: Actions -> "Post-quantum soundness kit" -> Run workflow, on the branch to
review. Tick "smoke" for a short trial; a smoke run is not a result. Every job uploads its
results and corpus as artifacts (kept 90 days).

## 5. Results

### 5.1 Quick run on the reference machine

`contrib/pq-soundness/run-all.sh quick` at commit 3f1876d (the kit's code as now, apart from
the later Plonky3 cross check), 2 cores, 7.8 GB, Rust 1.97.0: **21 PASS, 0 FAIL**, 28
minutes. The Plonky3 step was skipped there for want of network and passed in a separate
run of that step (with the cross check of section 11).

| Step | Result | Numbers |
|---|---|---|
| existing-suite | PASS | the crate's 16 verifier tests |
| honest | PASS | 12 witnesses satisfy the constraints; honest A8 mainnet proof verifies |
| trace-mutation | PASS | 442,368 mutations (3 witnesses x 36,864 cells x 4): 389,064 caught, 53,304 missed = 13,314 free cells (all in the reviewed list) and 48 partly noticed (the side bit on row 0 of non-path slots, 0 -> 1) |
| local-uniqueness | PASS | 342 blocks (22,311 constrained cells): rank full, 0 free directions, 0 second witnesses |
| second-witness | PASS | 144 pairs in 12 groups: 0 second witnesses |
| constraint-removal | PASS | 220 constraints; removal shown for 45 (43 by a cell change, 4 by a forgery); 8 of 8 variants caught; F06 proven under the variant without constraint 120: variant accepts, real verifier refuses |
| mutated-proofs | PASS | 7 changed witnesses proven: 6 refused, 1 free-cell change verifies (same statement) |
| forgery-proofs | PASS | 18 of 18 forged A8 payments refused; every one breaks a constraint |
| forgery-frames | PASS | 33 changed or misplaced frames refused; re-spend repeats its tag |
| withdrawal | PASS | 1,306 other descriptors give other contexts; rebinding breaks the proof |
| binding-bytes | PASS | 11,578 byte changes over every field of 3 frames: all refused |
| binding-words | PASS | 2,327 proof words changed and re-encoded: 2,326 Proof, 1 Encoding, 0 accepted |
| binding-splice | PASS | 42 splices refused |
| binding-cross | PASS | 96 network/profile combinations: each frame only under its own |
| proof-shapes | PASS | 126 wrong shapes: none accepted, **0 panic paths**; 10 shapes the wire format cannot carry |
| zk-structure | PASS | hiding on in all 12 frames |
| zk-sanity | PASS | two proofs of one witness share 0.55% of bytes; nothing zero or repeated |
| security | PASS | A8 128 / 107.6 / 45.0 / about 54 (conjectured / Johnson / unique / quantum); A9 100.4 Johnson, about 50 quantum; agrees with the library |
| plonky3 | PASS (separately) | 0.9.0-rc.2 at fe5e46d7; checksums verified; no 0.9.0; cross check with 0.8.0 passes both ways |
| fuzz | PASS | 60 s per target: frame_decode 5,626, verify_arbitrary 7,744, verify_mutated 4,992 executions; 0 crashes |
| determinism | PASS | 1,313 verdicts identical across release, debug assertions, one thread, shuffled order, small stack, memory cap; 0 caught panics; smallest verifier stack 45,036 bytes; smallest address space 20,472 KiB; peak resident memory about 13 MB |


### 5.2 Complete run on GitHub

Workflow run [52576622431](https://github.com/Veylorahlab/veylorah/actions/runs/52576622431)
(full mode, commit e54dd0b, 4-core `ubuntu-24.04` runners), and fuzz-only run
[52591740584](https://github.com/Veylorahlab/veylorah/actions/runs/52591740584) for
`verify_mutated` after the harness fix below.

| Job | Result | Numbers |
|---|---|---|
| core | PASS | crate tests and every bit of one A8 frame (393,216 verifications); 12 honest proofs (both profiles, both networks); 442,368 cell mutations, 0 outside the reviewed list; 2,856 pairs in 216 groups, 0 second witnesses; constraint removal 43 of 43 variants caught, F06 forgery under a variant refused by the real verifier; 33 frame forgeries; withdrawal; 67,252 proof words re-encoded, 0 accepted; 42 splices; 96 cross checks; 126 wrong shapes, 0 panic paths; ZK structure and sanity; security bits as in section 7; Plonky3 pin and 0.8.0 cross check |
| binding-bytes | PASS | 1,755,648 byte changes (every byte of all 12 saved frames, three changes each): all refused |
| local-uniqueness (2 shards) | PASS | 3,327 blocks of 2 and 12 rows (291,738 constrained cells): 28 first-order directions (the output-note hashes, section 13 item 2), 0 exact second witnesses |
| mutated-proofs (4 shards) | PASS | 176 changed witnesses really proven (A8: every column, every kind of row; A9: every column): 116 refused, 0 accepted; 60 changes of free cells give valid proofs of the same statement |
| forgery-proofs 0/2 (A8) | PASS | 18 of 18 forged A8 payments refused |
| forgery-proofs 1/2 (A9) | PASS | 18 of 18 forged A9 payments refused; every one breaks a constraint |
| fuzz (6 jobs, 4 h each) | PASS | 29,888,291 executions in total, 0 crashes: frame_decode 11,946,095 and verify_arbitrary 12,568,215 (run 52576622431); verify_mutated 5,373,981 after the kit fix (run 52591740584) |
| determinism | PASS | every corpus replayed: identical verdicts across release, debug assertions, one thread, shuffled order, small stack and memory cap; 0 caught panics (runs 52576622431 and 52591740584) |

**The first complete run found a bug in the kit, not in the verifier.** `verify_mutated` run 2
stopped after 56,061 executions on a panic in the kit's input decoder (`harness/src/lib.rs`,
`from_edits`): an edit that set a byte of the length prefix followed by a delete made the
decoder index past the frame before the verifier was called. The verifier refuses that frame
normally (Encoding). The decoder now clamps positions to the frame, the input is a seed of
the target, and `verify_mutated` was run again in full.


## 6. Forgery cases

Witness-level cases are real proofs: the wallet's construction of a payment is followed step
by step (`kit/mod.rs`, `witness`) with exactly one element made wrong, the prover is run
without its constraint check, and the frame is given to the consensus verifier. The column
"constraints" is the AIR's own verdict on the witness (constraint numbers as counted by the
kit; the same numbers in every row).

| Id | Invalid element | Constraints broken | Verifier |
|---|---|---|---|
| F01 | input note opened with a nonce not in its leaf (leaf not in the tree) | root checks (138, 163, 188, 214) | refused (Proof) |
| F02 | input opened with one unit more than its leaf holds (extra unit to change) | root checks of input 2 | refused |
| F03 | another wallet's note (real leaf, real path) spent with the attacker's key | owner-to-leaf copy (129, ...) | refused |
| F04 | spent tag computed with a key that does not own the note | tag key register (134, ...) | refused |
| F05 | second slot is the unproven dummy but carries 5 units | root check of input 2 (it is gated on a non-zero amount) | refused |
| F06 | outputs plus fee exceed inputs by one (value created) | final total = fee (120) | refused |
| F07 | outputs plus fee fall short by one (value destroyed) | 120 | refused |
| F08 | input total wraps past 2^64 | final carry zero (197) | refused |
| F09 | change chosen so the outputs balance only modulo 2^64 | 197 | refused |
| F10 | payment output of zero | non-zero amount (115) | refused |
| F11 | first input of zero | 115 | refused |
| F12 | payment output commits to 1000 more than the balance uses | amount limbs into the leaf (128) | refused |
| F13 | header names another real note-tree root | root checks | refused |
| F14 | header publishes a tag other than the computed one | tag result (141, ...) | refused |
| F15 | header publishes an output other than the computed one | output result (143, ...) | refused |
| F16 | header fee one higher than the balanced fee | 120 | refused |
| F17 | authentication path with a side bit of 2 | boolean and selection | refused |
| F18 | amount limb of 2^16 + x (same value) | limb range | refused |
| F19 | the same tag twice in one frame | | refused (Header) |
| F20 | the same output twice | | refused (Header) |
| F21 | test-network frame on mainnet, as it is and relabelled; mainnet frame relabelled | | refused (Header / Proof) |
| F22 | A9 frame relabelled as A8 | | refused |
| F23 | public value at the field modulus; non-zero padding | | refused (Header) |
| F24 | each of the 24 context bytes changed (where the withdrawal descriptor is bound) | | refused (Proof) |
| F25 | a note spent again in a second payment | | valid alone; repeats the first payment's tag, so the pool's spent-tag set refuses it (`pq_pool.cpp`; tests `pq_payment`, `pq_node`) |
| F26 | withdrawal descriptor mismatch: a real withdrawal frame; 1,306 other descriptors (every bit flipped, other network, other profile) give other contexts, so `parse_payment` step 6 refuses the pair; rewriting the context to match breaks the proof | | refused |

Decided by the node rather than the proof, and covered by the node's tests, not here: an
all-zero output (`EMPTY_OUTPUT`), the anchor window, tree capacity, the pool balance, and
the withdrawal amount against the fee (`pq_payment.cpp`, `pq_pool.cpp`;
`tests/unit_tests/pq_payment.cpp`, `pq_withdrawal.cpp`, `pq_node.cpp`).

The constraint-removal step adds a control: for each of the 220 constraints it records
whether its removal would be shown, by a single cell change that only it notices (43
constraints) or by a forgery that only it refuses (constraints 115, 120, 128, 197). For a
sample (all of them in full mode) it builds the variant without that constraint and checks
that the cell mutation then reports new free cells; and it proves F06 under the variant
without constraint 120: the variant's verifier accepts the forged proof, the real verifier
refuses it. **Limitation:** the removal of the other constraints (mostly the S-box and
round constraints of Poseidon2, each of which fails only together with the next row's
transition) is not shown by single-cell changes; a missing round constraint would need a
whole forged permutation to exploit, which the kit does not search for.

## 7. Security parameters

`contrib/pq-soundness/security_params.py` recomputes the level from the parameters the code
configures (read from the code by `kit_security_params`, not typed in), independently of
the library's calculator, and fails if the two differ by more than 2 bits.

Parameters: Goldilocks base field, cubic extension (|E| about 2^192), trace 1024 x 36 rows
and columns, doubled to 2^11 for zero knowledge; 220 constraints of degree at most 4; 8
quotient chunks; blowup 2^10; one fold of arity 16 to a final polynomial of 128; 256-bit
Keccak Merkle digests (128-bit collision resistance); A8 16 queries and 29 grinding bits, A9
14 and 31; batched functions 111 in the actual layout, 143 in the library's model.

| Regime (assumption) | A8 | A9 | Library calculator (A8 / A9) |
|---|---:|---:|---|
| conjectured (capacity conjecture; disproved in general) | 128 (hash cap; algebra about 189) | 128 | 128 / 128 |
| proven, Johnson bound, BCIKS20 constants (peer reviewed) | **107.6** | **100.4** | 108 / 100 (2026/2056 bound) |
| proven, unique decoding | 45.0 | 45.0 | 44 / 44 |
| generic quantum attacker (every term halved; BHT for collisions) | **about 54** | **about 50** | not computed |

In the Johnson regime the query term binds (A8: query 107.6, batching 108.2, folding 111.1,
DEEP 170.3, ALI 176.1; m = 8). The batched count (111 or 143) changes no figure by a whole
bit. A9 has no margin over 100.

**Analysis for the reviewer:** these figures hold under the random-oracle model for
Keccak, and only if the batched-FRI and DEEP-ALI analyses apply to the shared commitment
(section 8). The quantum figure is a generic estimate, not a QROM proof.

## 8. The shared commitment in `joint.rs` (analysis for the reviewer)

What it does (code: `src/pq/pq_rust/src/joint.rs`, prover half
`src/pq/pq_rust/src/prover/joint.rs`; written out in full in
[pq-crypto-analysis.md](pq-crypto-analysis.md), section 2):

- Stock Plonky3 with zero knowledge commits, after the constraint challenge alpha, the 8
  quotient chunks and the randomising polynomial R in separate Merkle trees, each matrix with
  its own 4 random columns, and observes both roots before drawing the out-of-domain point
  zeta (`StarkVerifierTranscript::ood_phase`).
- `joint.rs` commits R (3 base columns), the 8 chunks (3 columns each) and one shared set of 4
  random columns as **one** matrix of 31 columns in one hiding Merkle tree, and uses that root
  for both the quotient and the random commitment. Its `verify` requires the two roots to be
  equal, the trace claim to be one 36-wide matrix at two points, the R claim and each chunk
  claim to be at zeta on the same 2048-element domain, and then hands the base scheme one
  merged claim: "columns 0-2 of the joint matrix are R(zeta), columns 3-26 are the chunks at
  zeta". The trace stays in its own earlier tree. The transcript order is unchanged: trace
  root, public values, alpha; joint root (twice), zeta; then the opening argument.

Why it is plausible that the standard analysis applies: the underlying protocol (the IOP)
is the same; only which columns share a Merkle tree and how many pure-noise columns exist
differ. The batched FRI argument treats every column of every committed matrix as a
separate function of the same degree bound combined with powers of one challenge, whatever
tree it sits in, as long as every root is fixed before the challenge that depends on it.
The library's calculator, run with the conservative count of batched functions (143, the
stock layout), still gives 128 / 108, so the layout gets no credit for having fewer.

**Exactly what the reviewer must check** (the assumption the lab's figures rest on):

1. *Repackaging lemma.* For a hiding batched FRI over the two oracles (trace: 40 columns at
   zeta and omega-zeta; joint: 31 columns at zeta, all of degree < 2048), soundness is the
   same as for the stock layout of separate trees: the Merkle opening of one row binds each
   column separately, and the batching and proximity-gap terms count functions, not trees.
   ([pq-crypto-analysis.md](pq-crypto-analysis.md), section 3.3.)
2. *Ordering.* The joint root is absorbed before zeta, and the trace root and the public
   values before alpha (`uni-stark/src/verifier.rs`, `transcript.rs`), so R and the chunks are
   fixed before zeta, exactly as in stock Plonky3 where R is also observed in `ood_phase`.
3. *Merged claim.* The column order of the merged claim in `joint.rs::verify` matches the
   prover's commit order (`prover/joint.rs`); a mismatch would break completeness, not
   soundness, and the kit's honest proofs verify.
4. *Calculator fidelity.* `p3-security 0.9.0-rc.2` implements the theorems it cites with the
   parameters of section 7; the kit's independent recomputation agrees within 2 bits, and
   the 108 depends on a September 2026 preprint (107.6 without it).
5. *Quantum.* Whether the generic halving (about 54 bits for A8) is acceptable for a feature
   described as post-quantum; reaching about 100 quantum bits would need a larger challenge
   field, more queries or grinding, and longer digests (new frames, new review).

The kit's tests support but do not replace this: the binding of every part of the joint
opening (binding-words, binding-splice, the crate's `shared_openings_and_coordinates_are_bound`)
and the shape checks show that the joint claim cannot be bent; they cannot show the lemma.

## 9. Zero knowledge (analysis for the reviewer, with sanity tests)

How hiding is achieved (details and counting argument in
[pq-crypto-analysis.md](pq-crypto-analysis.md), section 4):

- `HidingFriPcs` with 4 random codewords: every trace column is randomised on the doubled
  domain (t'(X) = T(X) + Z_H(X) r(X), r uniform of degree < 1024), and 4 random columns are
  added to each committed matrix (`joint.rs`: one shared set for the joint matrix, which is
  enough because every matrix has the same height).
- The quotient chunks are randomised so that their recomposition is unchanged (Habock and
  Al Kindi), and the randomising polynomial R masks the FRI batch.
- Every Merkle leaf carries 4 random salt elements (`MerkleTreeHidingMmcs`); the FRI layers
  use the same hiding tree.
- The wallet's prover seeds both generators from the operating system for every proof
  (`prover/mod.rs`, `prove_payment`); the verifier's fixed seed is never drawn from.

Sanity tests (**not a proof of zero knowledge**):

- `kit_zk_structure`: in all 12 saved frames the randomising commitment and opening are
  present, the committed matrices are 31 and 40 wide (27 + 4, 36 + 4), and no salt is zero.
- `kit_zk_sanity`: two proofs of one witness agree in about 0.6% of their bytes (chance
  level plus the fixed length tables) and differ in every commitment; the trace values opened
  at the query points are non-zero and show no gross bias for any of the 40 columns,
  including columns that are mostly zero in the witness; the out-of-domain trace values of
  two different witnesses with the same public shape never coincide.

What is public by design and leaks by design: root (which recent anchor), the two tags, the
two output commitments, the fee, the context, the encrypted notes. Whether the second input
is a dummy is not visible.

## 10. Portability and panics (lab point 4)

The verifier catches a panic inside the proof library and reports `Reject::Internal`. Nodes
could disagree if the same frame could panic on one machine and not on another.

What the kit found:

- **No panic path.** `kit_proof_shapes` (63 shape changes x 2 profiles, every list of the
  proof made shorter, longer or empty, Merkle caps, degree, the out-of-domain witness), the
  binding steps and the fuzz targets reached no panic: every malformed proof is refused with
  an ordinary error (Header, Encoding or Proof). The fuzz targets treat any panic, even a
  caught one, as a failure. `panic-paths.txt` lists any that appear.
- **Same verdicts everywhere.** `determinism.sh` replays the negative corpus, the saved
  frames and the fuzz corpora under the release build, a build with debug assertions, one
  CPU, a shuffled order (no state carried between verifications), the verifier on a thread
  with twice the smallest stack that works, and an address-space limit of 1.5 times the
  smallest that works: the verdicts are identical byte for byte.
- **Below the limits the process dies, it does not answer differently.** Stack overflow and
  allocation failure abort a Rust process; neither unwinds, so neither can become a
  rejection. The script checks at every probe that a run that did not complete printed no
  verdict that differs. The smallest stack and address space are in the results.

Analysis for the reviewer: the remaining ways nodes could differ are (a) a panic that
depends on the machine (none found; the decoder bounds every allocation to 1 MiB and
requires the canonical encoding, the verifier's work is bounded by the fixed profile), (b)
building the crate with `panic = "abort"` (then any panic would stop the node instead of
rejecting; `pq::selftest()` checks the built library unwinds), and (c) a node with too
little stack for the verifier thread (it would crash, not accept). The packaging of the
library next to the FCMP++ library (`ld -r`, local symbols) is outside the kit.

## 11. Plonky3 (lab point 5)

`plonky3_pin.sh` records (results in `plonky3.txt`):

- Pinned: every `p3-*` crate at **0.9.0-rc.2**, upstream commit
  **fe5e46d755b8a7d9069778361e21b33e5978b377**; the crates.io checksums in `Cargo.lock` are
  verified against the downloaded packages.
- crates.io has no final 0.9.0 (versions: 0.9.0-rc.2 of 2026-10-16, 0.9.0-rc.1, then the
  final 0.8.0 of 2026-09-23). The nearest final release is the older 0.8.0; the script
  writes the source diff 0.8.0 -> 0.9.0-rc.2 for the crates the verifier runs (largest in
  `p3-merkle-tree`, `p3-fri`, `p3-keccak`, `p3-matrix`, `p3-field`).
- Would a move change proof bytes? The proof is the bincode encoding of Plonky3's `Proof`,
  re-packed by `codec.rs` against a schema locked to this candidate, and its challenges come
  from the transcript. Any upstream change to the proof structure, its serialisation, the
  transcript or the hash plumbing changes the bytes or the challenges; the crate's
  `fixtures_verify` and the kit's `binding-cross` then fail on the saved frames.
- **Cross check against the final 0.8.0** (done by the script every run): the verifier crate,
  unchanged, builds against 0.8.0 with only the version numbers moved; the crate's tests pass
  there, so the 12 saved frames made with 0.9.0-rc.2 verify and re-encode exactly under 0.8.0;
  and a proof made by the wallet's prover built against 0.8.0 verifies with the pinned
  0.9.0-rc.2. **For this verifier the release candidate and the last final release produce
  and accept the same proofs.** The differences between them (diff above) are outside the
  bytes and challenges this proof uses.
- Moving to a final 0.9.0 when it appears means: diff review of `p3-fri/hiding_pcs.rs`,
  `p3-uni-stark/verifier.rs`, `p3-challenger/fs`, `p3-merkle-tree/hiding_mmcs.rs`; the cross
  check of this script against it; and this kit run again. Known advisories (CVE-2026-46654,
  GHSA-3g92-f9ch-qjcm) do not appear to apply to this configuration
  ([pq-crypto-analysis.md](pq-crypto-analysis.md), finding F6).

## 12. Checklist: the lab's open points

| Lab point | Evidence from the kit | Still the reviewer's judgement |
|---|---|---|
| 1. Security level of the shared commitment | Bits recomputed independently (107.6 proven, 128 conjectured cap, about 54 quantum for A8; section 7); every part of the joint opening bound (binding-words, binding-splice); no wrong shape accepted; written analysis [pq-crypto-analysis.md](pq-crypto-analysis.md) sections 2-3 | The repackaging lemma and the five checks of section 8; whether ~108 classical / ~54 quantum is enough for mainnet; the 2026 preprint behind the library's 108 |
| 2. Zero knowledge | Hiding on in every frame; fresh randomness per proof; sanity tests (section 9); analysis section 4 of the crypto analysis | A simulator argument for this composition; the tag and commitment derivations as PRF/hiding |
| 3. Negative / forgery suite | 18 forged witnesses proven and refused, on both profiles in full mode; 8 frame-level cases and every context byte; withdrawal mismatch; every cell mutated, local uniqueness, constraint-removal control; every byte and word of the proof; splices; cross-network (sections 5, 6) | Whether the list of attacks is complete; the constraints the kit cannot show missing (section 6, limitation) |
| 4. Portability, panics | No panic path found (shapes, binding, fuzzing); identical verdicts across builds, threads, order, stack, memory; resource exhaustion aborts and never answers differently (section 10) | Building with unwinding in the node; the stack the node gives the verifying thread; the `ld -r` packaging |
| 5. Plonky3 release candidate | Exact pin and commit, verified checksums; no final 0.9.0 exists; diff to the final 0.8.0; the verifier builds against 0.8.0 and proofs are interchangeable both ways (section 11) | Accepting a release candidate for mainnet, pinning the final 0.8.0 instead (same proofs), or waiting for 0.9.0 and re-running everything |

## 13. Findings

No soundness hole and no way for nodes to disagree was found. For the reviewer:

1. **Classical figures only** (lab point 1): about 108 proven classical, about 54 quantum
   for A8; A9 100 / 50 with no margin. This is the main limit of what "post-quantum" can
   mean for this proof today.
2. **First-order directions in full mode are hash collisions, not witnesses.** Over whole
   12-row slots, local-uniqueness finds 4 first-order directions in the first hash of each
   output note (rows 912-923 and 960-971: H(owner, nonce, 2), where both owner and nonce are
   free witness): the derivative of an 8-word input -> 4-word digest map always has a
   4-dimensional kernel. Each direction is tried exactly and none is a second witness; moving
   along one would need a Poseidon2 collision on the digest. The cells of every direction are
   listed in `local-uniqueness.txt`.
3. **Free cells are not a second statement.** 4,438 cells of each witness are read by no
   constraint (padding, S-box helpers of the last row of a permutation, unused columns of the
   amount slots, the side bit outside row 0, the second-amount register outside its window).
   Each kind is explained in `expected-free-cells.txt`; changing one leaves the statement as it
   is, and a proof with one changed verifies (mutated-proofs). Constrained cells are locally
   unique (local-uniqueness).
4. **The second input's membership check is gated on its amount** (`ROOT+1 * a[32]`). A
   zero-amount dummy is not checked against the tree, by design; a dummy with value is
   refused (F05). The gate relies on the amount sum of four range-checked 16-bit limbs, which
   cannot wrap to zero in the field.
5. **Withdrawal binding** uses 23 bytes (184 bits) of SHA3-256 in the context. Only the
   sender could exploit a collision (about 2^92 work, about 2^61 by a quantum collision
   search) and would only get a frame that fits two of their own descriptors; recorded for
   completeness.
6. **The kit cannot show every missing constraint** (section 6): removals of Poseidon2 round
   constraints are not caught by single-cell changes.

Nothing here blocks the activation by itself; points 1 and 5 of section 12 are decisions for
the review.
