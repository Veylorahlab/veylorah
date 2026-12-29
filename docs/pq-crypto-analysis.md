# Veylorah post-quantum payment proof: cryptographic analysis of the shared commitment (`joint.rs`) and zero knowledge

Date: 29 December 2026
Code examined: `vey-mainnet-pq`, branch `mainnet/pq-activation`, head `c3f474f`, crate `src/pq/pq_rust`. Plonky3 is pinned to `0.9.0-rc.2`; the sources were read from the local cargo registry.
Status: this is a careful reading of the code plus a paper-level argument. **It is not a formal proof, and it does not replace an independent cryptographer's review.**

Evidence labels used throughout:

- **[CODE]**: verified by reading the code at the stated version.
- **[RUN]**: reproduced by running the proof library's own security calculator, in a scratch copy outside the repository (see Appendix A). No repository file was changed.
- **[THM x]**: follows from published theorem x, with its parameters plugged in by me.
- **[CONJ y]**: relies on conjecture y.
- **[ARG]**: my own argument, written out so that a reviewer can check it. It is not peer-reviewed.
- **[NOT CHECKED]**: outside what I verified.

---

## 0. Summary in plain English

**What the shared commitment is.** A proof normally commits, in its second round, to two things in two separate Merkle trees: the "quotient" (which shows the payment rules hold) and a "randomiser" (pure noise that hides the witness). `joint.rs` puts both into **one** Merkle tree, as one wide table of 31 columns. The trace keeps its own tree, as before. Nothing else changes: same field, same FRI parameters, same order of hashing.

**Does the shared commitment break soundness?** I found no flaw. The mathematical protocol underneath (the IOP) is the same one stock Plonky3 runs. Only the packaging differs: which columns share a Merkle tree, and how many pure-noise columns there are. The standard soundness analysis never depends on that packaging, as long as every commitment is hashed into the transcript before the challenge that depends on it. I checked that ordering in the code. I set out this "it's only repackaging" argument (section 3.3) so a reviewer can check it. If it holds, the gap the lab flagged ("a model not shown to apply to the shared commitment") is closed.

**How many bits of security?**

| Regime | A8 (mainnet profile) | A9 (experimental) |
|---|---|---|
| (i) Standard "up-to-capacity" conjecture (calculator's "random words" variant) | **128**. The cap is the 256-bit Keccak Merkle hash's collision resistance; the algebra alone gives about 163 | 128 |
| (ii) Proven, Johnson-bound regime, using the bound the library cites (Dao–Kominers–Thaler, preprint, Sept 2026) | **108.99** | 100.99 |
| (ii′) Proven, Johnson regime, using only the older peer-reviewed BCIKS20 theorem (my calculation) | **about 107.6** | about 100.4 |
| (iii) After the 2025–26 counterexamples to the capacity conjecture | treat (i) as unreliable and use (ii)/(ii′) as the headline | same |
| Against a quantum attacker (generic Grover-type halving of every soundness term; collisions by BHT) | **about 54** | about 50 |

So the lab's **128 / 108 figures hold for the shared-commitment layout**, as classical figures, if the repackaging argument holds. Three caveats. (a) The 128 rests on a conjecture that has been disproved in general. (b) The library's 108.99 uses a 2026 preprint; with only the peer-reviewed theorem it is about 107.6. (c) **Against a quantum attacker the generic figure is roughly half (about 54 bits).** That matters for anything sold as "post-quantum".

**Zero knowledge.** Masking is switched on for every committed table. The trace has random rows, 4 random columns and salted Merkle leaves. The quotient chunks use the Haböck–Al Kindi randomisation. The randomiser and the 4 shared noise columns are fully random. The FRI layers use salted trees. The randomness is far more than the openings need: 1,024 random values per column against a required 38 to 44. The wallet's prover draws all its randomness fresh from the operating system for every proof. The fixed seed in the node's configuration is used only by the verifier, which never draws from it. Folding the per-chunk noise columns into one shared set does not weaken hiding here, because every committed table has the same height. **Verdict: ZK looks correctly enabled. Not formally proven** (section 4).

**Issues found.** No critical or high-severity cryptographic flaw. Ranked findings are in section 5:

- **Medium (claims):** the quoted bit figures are classical. Quantum figures are about half.
- **Low:** the header (encrypted notes, context, network tag, withdrawal descriptor) is bound only through Fiat–Shamir, not through a constraint. That is standard practice, but it relies on simulation-extractability, which has not been shown for this exact transcript.
- **Low:** A9 has no margin. By the peer-reviewed theorem alone it sits at 100.4 bits.
- **Info:** the conjectured figure rests on a disproved conjecture.
- **Info:** the release candidate, and two Plonky3 advisories that do not appear to affect this configuration.
- **Info:** a doc sentence says Fiat–Shamir is what stops a proof moving to another root, tag or fee. Those are in fact AIR constraints.

**Still unproven.** Section 6 lists eight statements for an external cryptographer to check. The main ones: the repackaging lemma; the exact theorems the calculator implements; ZK as a formal simulator argument; simulation-extractability of this transcript; and the quantum (QROM) bound.

---

## 1. Scope and method

What I read:

- `docs/pq-testnet.md` (esp. "For the reviewer", item 1), `docs/testnet-unified.md`, `docs/mainnet-pq-activation.md`.
- `src/pq/pq_rust/src/{lib.rs, joint.rs, air.rs, codec.rs}` and `src/prover/{joint.rs, mod.rs}`.
- Plonky3 `0.9.0-rc.2`:
  - `p3-uni-stark/src/{verifier.rs, transcript.rs, security.rs}`
  - `p3-fri/src/{hiding_pcs.rs, two_adic_pcs.rs (verify), pcs_transcript.rs, transcript.rs, config.rs (fold_schedule)}`
  - `p3-merkle-tree/src/hiding_mmcs.rs`
  - `p3-challenger/src/{serializing_challenger.rs, fs/state/verifier.rs, fs/domain_separator.rs}`
  - `p3-security` (the report API only)
  - `rand-0.10.5` (`make_rng`)

Literature: see section 7.

Not done:

- No full audit of the AIR's constraints (statement correctness: amounts, Merkle path, tag derivation). I note a few observations only.
- No review of the note encryption (ML-KEM-768 + X25519).
- No review of the C++ consensus code.
- No formal proofs.

---

## 2. (A) What `joint.rs` does, written out

### 2.1 Fixed parameters [CODE, `lib.rs`]

- Base field: F = Goldilocks, p = 2^64 − 2^32 + 1.
- Challenge field: E = cubic trinomial extension, [E:F] = 3, |E| ≈ 2^192.
- Trace: N = 1024 rows, W = 36 columns, 45 periodic columns (selectors and round constants), 32 public values.
- Constraints: 220, maximum degree 4 [RUN].
- Zero knowledge doubles the trace domain: H_N ⊂ H_2N, |H_2N| = 2048, `degree_bits = 11` (enforced by `verify_inner`).
- FRI: log_blowup = 10 (rate ρ = 2^−10). LDE domain L = g·H_{2^21}, g = `F::GENERATOR`. One folding round of arity 16 (2^11 → 2^7), then a final polynomial of 128 E-coefficients.
- Queries and grinding:
  - A8: 16 queries, 29 query-PoW bits.
  - A9: 14 queries, 31 query-PoW bits.
  - Commit-phase, batch and out-of-domain PoW are all 0. `ood_pow_witness` must be 0.
- PCS: `HidingFriPcs` with 4 random codewords (`num_random_codewords = 4`).
- Hashes:
  - MMCS: `MerkleTreeHidingMmcs`, a Keccak-f sponge (rate 17 lanes), 256-bit digests, 4 Goldilocks salt elements per leaf. The FRI commit-phase MMCS is the same hiding tree, wrapped in `ExtensionMmcs`.
  - Challenger: `SerializingChallenger64` over `HashChallenger<Keccak256>`, initialised with `"VEY06/A8"` / `"VEY06/A9"`. Field elements are drawn by rejection sampling, so they are uniform [CODE].

### 2.2 The protocol as the joint layout runs it

**Notation.**

- Z_S(X) is the vanishing polynomial of S.
- ω = generator of H_N.
- Every committed column is a base-field polynomial of degree < 2N, given as evaluations on L.

**Round 1: trace.**

- For each trace column j, the prover forms t′_j ∈ F[X]_{<2N} with t′_j|_{H_N} = trace_j. Its values on H_2N∖H_N are uniform random. Equivalently, t′_j = T_j + Z_{H_N}·r_j, where r_j is uniform of degree < N.
- It appends 4 columns c^T_1..c^T_4, uniform in F[X]_{<2N}.
- It commits the 40-column matrix in tree 𝒯, with salted leaves.
- Transcript, in order [CODE `uni-stark/transcript.rs`]:
  1. seed (protocol id, pattern hash, shape: heights, widths, chunk count, …)
  2. root(𝒯)
  3. the 32 public values
  4. → α ∈ E

**Round 2: quotient and randomiser, in one tree.**

- Q = C_α / Z_{H_N}, where C_α(X) = Σ_j α^j C_j(t′(X), t′(ωX), periodic(X), selectors).
- Q is evaluated on a disjoint quotient domain of size 8·2N, split into 8 cosets D_0..D_7 of size N.
- Each chunk is randomised (Plonky3 `HidingFriPcs::get_quotient_ldes`, following Haböck–Al Kindi §4.2):
  - q′_i = q_i + Z_{D_i}·τ_i, with τ_i uniform of degree < N for i < 7;
  - τ_7 = −Σ_{i<7} (c_i/c_7)·τ_i, with Lagrange normalisers c_i.
  - So Σ_i zps_i(X)·q′_i(X) = Q(X) identically.
  - Each q′_i has degree < 2N and is written as 3 base-field coordinate columns.
- The adapter (`prover/joint.rs::get_quotient_ldes`) then:
  - keeps only the 3 coordinate columns of each chunk (it drops each chunk's own 4 Plonky3 noise columns);
  - draws, with `rand::make_rng()`, R ∈ E[X]_{<2N} (3 columns) and c^J_1..c^J_4 ∈ F[X]_{<2N}, all uniform;
  - builds one matrix 𝒥 of width 31, column order **[R(3) | q′_0(3) | … | q′_7(3) | c^J(4)]**, height 2^21, and commits it with salted leaves.
- Transcript:
  1. root(𝒥) as `quotient_commitment`
  2. root(𝒥) again as `random_commitment` (the verifier requires the two to be equal)
  3. (no OOD grinding)
  4. → ζ ∈ E. Rejected if Z_{H_N}(ζ) = 0.

**Opening (PCS).**

- Claims, built by the verifier from its own data [CODE `uni-stark/verifier.rs::prepare_opening_claims`]: random@ζ (3), trace@{ζ, ωζ} (36 each), chunk_i@ζ (3 each).
- `joint.rs::verify` [CODE] checks:
  - exactly 3 roles, with root(random) = root(quotient);
  - 1 random matrix and 8 chunk matrices, all on domains of size 2N;
  - the chunks opened only at the random-claim point;
  - the trace at 2 points, the first equal to ζ.
- It then concatenates the chunk values after R's values into **one claim**: matrix 𝒥 at ζ with 27 values. It calls the stock `HidingFriPcs::verify` with the rounds [𝒥, 𝒯].
- `HidingFriPcs::verify` appends the 4 hidden codeword values per (matrix, point), so 𝒥 has 31 values and 𝒯 has 40 + 40.
- PCS transcript [CODE `two_adic_pcs.rs::verify`, `pcs_transcript.rs`]:
  1. absorb every claimed value in (commitment, matrix, point) order: 𝒥@ζ, then 𝒯@ζ, then 𝒯@ωζ
  2. → γ ∈ E
- The batched DEEP polynomial is B(X) = Σ_{k=0}^{110} γ^k·(f_k(X) − y_k)/(X − z_k), over the 31 + 80 = **111** (column, point) pairs.
- FRI transcript [CODE `p3-fri/transcript.rs`]:
  1. root(B-layer) → β
  2. final polynomial (128 E-coefficients)
  3. 29-bit (A8) PoW
  4. 16 query indices
- The sub-protocols keep absorbing into the same sponge. They do not reset it: `DomainSeparator::seed` observes into the existing state [CODE `p3-challenger/fs/state/verifier.rs`, `domain_separator.rs`].
- For each query, the prover opens the row of 𝒥 and the row of 𝒯 (with salts and paths) and the 16-wide B-layer row.

**Final STARK check** [CODE]:

- Q(ζ) = Σ_i zps_i(ζ)·q′_i(ζ), using the original chunk domains D_i.
- The verifier then checks C_α(ζ)·Z_{H_N}(ζ)^{−1} = Q(ζ). The opened R(ζ) is used in **no** check: it exists only to mask B.

**What is shared, and what differs from stock Plonky3.** Stock Plonky3 commits round 2 as two trees:

- 𝒬: 8 matrices, each 3 + 4 columns;
- ℛ: 1 matrix, 3 + 4 columns.

That gives 143 batched (column, point) pairs. The joint layout:

- merges both trees into one tree with one matrix;
- keeps one set of 4 noise columns instead of nine sets (36 columns);
- absorbs the same root twice.

The round structure is unchanged: both commitments sit between α and ζ in either layout.

---

## 3. (B) Soundness

### 3.1 Step-by-step check of the argument's preconditions

| # | Precondition of the standard DEEP-ALI + batched-FRI analysis | Joint layout | Evidence |
|---|---|---|---|
| 1 | Statement (public values, AIR shape) absorbed before the first challenge | Public values absorbed after root(𝒯), before α. Shape is in the seed. The constraint polynomials themselves are not absorbed, but the verifier holds a fixed AIR, so this is harmless | [CODE] |
| 2 | Trace oracle committed before α | Yes | [CODE] |
| 3 | Quotient **and** randomiser committed before ζ | Yes, one root, absorbed (twice) before ζ | [CODE] |
| 4 | ζ outside H_N | Rejected if Z_{H_N}(ζ) = 0 | [CODE] |
| 5 | All claimed evaluations absorbed before the batching challenge γ | Yes, per (commitment, matrix, point), including the 4 hidden values per point | [CODE] |
| 6 | FRI: each layer root absorbed before its folding challenge; final polynomial and PoW absorbed before query indices | Yes | [CODE, transcript description; I did not re-trace `verify_fri` line by line] |
| 7 | Sub-protocol transcripts chained to the outer sponge (no reset) | Yes | [CODE] |
| 8 | Claims (domains, points, widths) come from the verifier, not the proof | Yes. `joint.rs` checks sizes only, but every domain and point it receives is verifier-built. The chunk domains equal the randomiser's domain (natural H_2N, shift 1), so substituting the randomiser's domain loses nothing | [CODE] |
| 9 | A uniform degree bound per batched polynomial | All 31 + 40 columns have height 2^21 at blowup 2^10, so degree < 2^11 for every column. No "mixed degree" correction is needed, and there is no degree-bound gap from merging | [CODE] |
| 10 | Row width pinned when authenticating a Merkle opening | `MerkleTreeHidingMmcs::verify_batch` pins each opened row to the claimed width before salting. The width (31 / 40) comes from the claims | [CODE] |
| 11 | Proof shape canonical, no free proof bytes | `degree_bits = 11`, `ood_pow_witness = 0`, canonical re-encoding, zero padding, 1 MiB budget | [CODE] |
| 12 | Randomiser unconstrained | Correct by design. R is committed before γ, so a malicious R cannot depend on γ. Its opened value is bound by FRI and enters no check | [CODE] |
| 13 | Challenge sampling uniform | Rejection sampling for field elements. Uniform bit sampling for indices | [CODE] |

**Cross-terms.** Merging columns into one matrix changes only which γ-powers multiply which columns: 𝒥's 31 columns take powers 0..30, 𝒯's 80 pairs take 31..110. The batching analysis treats B as a γ-power combination of k = 111 functions in any fixed order. No cross-term appears. The stock layout uses k = 143. Fewer functions gives a marginally tighter batching term.

### 3.2 Parameters entering the bound

| Parameter | Value |
|---|---|
| |E| | p^3 ≈ 2^192.0 (the calculator uses 191 bits, which is conservative) |
| Code length, rate | n = 2^21, ρ = 2^−10 |
| Queries / PoW | A8 16 / 29; A9 14 / 31 |
| Batched functions k | 111 (joint) vs 143 (stock); both checked by `scheme()` |
| FRI rounds | 1 round of arity 16; final degree < 128 |
| Constraints / max degree | 220 / 4 |
| Merkle digest | 256 bits, so 128-bit classical collision resistance |

### 3.3 The repackaging lemma (the core of question B) [ARG]

> **Lemma (informal).** Let Π be the IOP run by stock Plonky3 hiding uni-STARK with this AIR, and Π_J the IOP run by the joint layout. Π_J is obtained from Π by:
> (a) removing the honest prover's 32 extra noise columns in round 2 (keeping 4);
> (b) committing the round-2 oracles in one Merkle tree instead of two.
> Then Π_J's round-by-round soundness error is bounded by the same expression as Π's, with the number of batched functions k = 111 instead of 143. The BCS compilation of Π_J, which commits all of one round's oracles in one Merkle tree with leaves = rows, is the textbook BCS compilation.

*Sketch.*

1. In the IOP model, oracles are polynomials. The verifier of Π_J asks exactly Π's questions about the trace, the chunks and R, minus questions about columns that no longer exist. Noise columns are a prover-side choice. A malicious prover could fill them with anything in either protocol, and the verifier only low-degree-tests them. So removing them shrinks the batch from 143 to 111 functions and changes nothing else.
2. The RBR analysis of DEEP-ALI with batched FRI depends on these things only:
   - (i) commitment order relative to challenges (unchanged; table 3.1 rows 1–7);
   - (ii) the degree bounds (unchanged, row 9);
   - (iii) k, |E|, ρ, n, queries and PoW.
   It does not depend on the number of Merkle trees per round. (References for the analysis: Atapoor–Delpech de Saint Guilhem–Al Kindi 2024/1553, Theorems 2–3; ethSTARK 2021/582; BCIKS20.)
3. BCS compiles each round's oracles into a Merkle commitment. A single tree whose leaves concatenate all oracles' symbols at a position is the standard instantiation. Binding reduces to collision resistance of the leaf hash, which is fixed-length (widths pinned, row 10).

*What a reviewer must confirm:*

- (1) the cited theorems indeed have no hidden "one oracle per tree" or "randomiser in its own round" assumption;
- (2) nothing in the ZK quotient randomisation is used for soundness (I believe it is not: Q is checked only through the identity at ζ, and the recomposed Q has degree < 9N, so the DEEP-ALI degree term uses about 10N, which is negligible against |E|).

If the lemma holds, **the lab's caveat that the calculator "assumes a model not shown to apply to the shared commitment" is resolved**: the shared commitment *is* the model, with k = 111.

### 3.4 Security levels

All figures are classical bits, −log2 of the soundness error, for one proof.

**Calculator output** [RUN], `p3-security 0.9.0-rc.2`, exactly as `lib.rs::scheme()` parameterises it:

| Term | Conjectured | Proven UDR | Proven LDR (Johnson, m = 1000) |
|---|---|---|---|
| AIR composition (α) | 183.22 | 183.22 | 168.25 |
| DEEP-ALI (ζ) | 176.83 | 176.83 | 161.86 |
| FRI query phase | 187.66 | | |
| FRI commit phase | 166.09 | | |
| Low-degree test (UDR / LDR) | | 44.98 | **108.99** |
| Batch combination (k = 111) | 163.22 | 163.22 | 121.90 |
| Commitment collisions | **128.00** | 128.00 | 128.00 |
| **Result A8** | **128** | 44.98 | **108.99** |
| **Result A9** | 128 | 44.98 | **100.99** |

With k = 143 (stock layout) the batch terms are 162.85 / 121.53, and the result is unchanged. Legacy ethSTARK formula: 128 (capped).

**(i) Standard conjecture.** The "random words" refinement (Diamond–Gruen 2025/2010) of the capacity conjecture gives about 187.7 bits for the A8 query phase. The binding term is the **hash collision cap of 128**. The algebraic minimum is 163.2. [CONJ: DG25's amended capacity conjecture, with rate bounded away from zero]

**(ii) Proven, Johnson regime.** The query term is s·(−log2(√ρ·(1 + 1/2m))) + PoW = 16 × 4.9993 + 29 = 108.99 (A8), 14 × 4.9993 + 31 = 100.99 (A9). The calculator's batching and commit terms use the MCA bound it attributes to Dao–Kominers–Thaler 2026/2056 (Theorem 5.12 / Eq. 88). [THM, but a preprint posted September 2026 and not yet peer-reviewed; I did not check its Theorem 5.12, the page I fetched does not show it]

**(ii′) Proven, Johnson regime, peer-reviewed theorem only** [THM BCIKS20, Thm 1.5 style; my calculation]:

- ε_batch = (k−1)(m+½)^7·n²/(3ρ^{3/2}|E|)
- ε_fold = 15·(same)
- ε_query = (√ρ(1+1/2m))^s·2^−pow
- ε_DEEP ≈ L·10N/|E| with L = (m+½)/√ρ

Optimising over m:

- **A8: 107.6 bits** (m = 8; query 107.6, batch 108.2, fold 111.1, DEEP 170.6)
- **A9: 100.4 bits** (m = 17)

So the lab's "108" holds to within about 1.4 bits using only peer-reviewed results. A9 would fail the crate's own `b >= 100` guard if that guard were computed with BCIKS20 instead of the 2026 bound. (Closed-form constants differ slightly between paper versions; treat ±1 bit.)

**(iii) After the recent negative results.**

- Crites–Stewart (2025/2046) disprove the up-to-capacity correlated-agreement, mutual-correlated-agreement (WHIR) and list-decodability (DEEP-FRI) conjectures.
- Diamond–Gruen (2025/2010) disprove the BCIKS capacity conjecture, using families whose rate tends to 0 and radius tends to 1. Their amendment covers only rate bounded away from zero, and they state limited confidence even in that. ρ = 2^−10 is a *low* rate, so whether it is "bounded away from zero" is a judgement call.
- Krachun–Kazanin–Haböck (2026/782; expanded by Kambiré, arXiv 2604.09724) show proximity gaps fail at distance Θ(1/log n) below capacity, for RS codes over prime fields of size polynomial in n.
- Kominers–Thaler–Zheng (2026/1894) show the 1.5-Johnson bound is tight for *general* linear codes, not RS.
- Gao et al. (arXiv 2607.10572) give MCA lower bounds that are about 2/q for large q, so negligible here.

None of these constructions is known to apply to RS codes over the 2^192-element extension field with n = 2^21, ρ = 2^−10. But they remove the basis for relying on the capacity conjecture. **Conclusion: the 128 figure should not be the headline; the proven 107.6–109 should.** The conjectured algebraic terms do not bind anyway: the hash cap does.

**Quantum adversaries** [ARG, using Chiesa–Manohar–Spooner 2019/834]:

- The BCS/Micali construction is sound in the QROM, with errors that degrade roughly quadratically in the number of queries (a bound of the form O(t²·ε + t³/2^λ); check the exact statement in the paper).
- Concretely, Grover search over Fiat–Shamir retries halves each term's bits:
  - query phase (PoW included): 108.99 → about 54.5;
  - batch: 121.9 → about 61;
  - conjectured query: 187.7 → about 94.
- Merkle collisions: BHT gives about 2^85 quantum queries (with a large quantum memory). Practical cost estimates suggest it is no better than classical, at 128.
- **Generic post-quantum soundness of A8 is therefore about 54 bits (proven regime), A9 about 50.** This is the same "halving" that applies to every hash-based STARK. It is not a flaw of `joint.rs`, but it directly affects how the system may be described.
- Reaching about 100 quantum bits under proven bounds would need more than queries:
  - |E|=2^192 caps the proven batching term near 122 classical / 61 quantum;
  - so it would need a larger challenge field (degree-4+ extension, or a bigger base field);
  - plus about 40 queries at this rate, or more grinding;
  - plus 384/512-bit Merkle digests.

---

## 4. (C) Zero knowledge

### 4.1 Is hiding enabled for every committed oracle?

| Oracle | Masking | Randomness vs. disclosure | Evidence |
|---|---|---|---|
| Trace 𝒯 (36 cols) | t′_j = T_j + Z_{H_N}·r_j, r_j uniform of degree < N (interleaved random rows); 4 random codeword columns; salted leaves | N = 1024 base-field degrees of freedom per column. Disclosed: 2 E-points (6 base functionals) + 16 query values (+16 virtual values at ω·x for Q(x), per HA24 §4.2), well below 1024. Library budget check: 2·(16 + 3·2) = 44 ≤ 1024 | [CODE `HidingFriPcs::commit`, `check_hiding_budget`] |
| Quotient chunks q′_i (8 × 3 cols, in 𝒥) | Haböck–Al Kindi §4.2: Z_{D_i}·τ_i, with the last τ correlated so the recomposed Q is unchanged | 7·1024 degrees of freedom per coordinate; disclosed 8 × (3 + 16) functionals minus the one identity at ζ the verifier already knows. Budget 38 ≤ 1024 | [CODE] |
| Randomiser R (3 cols, in 𝒥) | Uniform E[X]_{<2N} from `rand::make_rng()` | Masks B, which has degree < 2N−1. See 4.2 | [CODE `prover/joint.rs`] |
| Shared noise columns c^J (4, in 𝒥) | Uniform F[X]_{<2N} | ≥ [E:F] = 3, so they give an extra E-uniform mask | [CODE] |
| FRI layer (B) | Salted hiding tree via `ExtensionMmcs<MerkleTreeHidingMmcs>` | Revealed: ≤ 16 × 16 B-values + 128 final coefficients | [CODE] |
| Merkle leaves (all trees) | 4 salt elements (256 bits) per leaf per matrix | Hides unopened rows; meets the 2016/116 requirement | [CODE] |

### 4.2 Does sharing the noise columns weaken hiding? [ARG]

Plonky3 gives every matrix its own ≥ [E:F] random codewords because, in multi-height FRI, matrices of different heights enter at different folding rounds, and each height's contribution must be masked separately. Here **every committed matrix has height 2^21**, so all contributions enter B together.

B already contains γ^{k_R}·(R − R(ζ))/(X − ζ). Condition on R(ζ) and on R at the 16 query points: R = R_0 + Z_S·U with |S| = 17 and U uniform of degree < 2031. The perturbation of B is then uniform over polynomials of degree < 2047 that vanish at the query points.

The verifier sees about 240 further B-values (query siblings) and 128 final-polynomial coefficients. Of those, 16 linear relations are fixed by the queried cosets. That is about 352 independent functionals, against 2031 degrees of freedom. The shared c^J add another E-uniform mask. So FRI-level leakage is simulatable.

The opened rows of 𝒥 and 𝒯 at query points are covered by the per-polynomial masks in 4.1. **Folding the per-chunk noise columns into one set does not reduce hiding here.** This is a counting argument in the style of HA24, not a formal simulator proof.

### 4.3 Randomness handling [CODE]

- The wallet prover (`prover/mod.rs::prove_payment`) calls `scheme(&air, profile, rand::make_rng(), rand::make_rng())` **per proof**. Both the Merkle-salt generator and the PCS generator are seeded from the OS. `rand 0.10.5`: `make_rng` = `from_rng(thread_rng)` or `SysRng`, both OS-seeded CSPRNGs. The `prover` feature enables `rand/sys_rng`.
- `HidingFriPcs` forks a private `StdRng` per masking call. Prover data may be opened only once (`opened` flag), so the same masks cannot be disclosed twice.
- The adapter's own R / c^J draw uses `rand::make_rng()`. Its `pending` slot asserts "one proof per context".
- The node's `configured()` uses `StdRng::seed_from_u64(0)` for both generators. The verifier paths never draw from them: `HidingFriPcs::verify_with_preprocessing` and `MerkleTreeHidingMmcs::verify_batch` do not touch `rng`. The prover entry points in the verifier-only `joint.rs` panic. **Confirmed: the prover uses fresh randomness; the constant seed is verifier-only.** A residual risk is anyone reusing `configured()` to prove. The code comment warns about this; a type-level separation would be stronger.
- Fiat–Shamir challenges are derived only from the transcript (no prover randomness), which is correct.

### 4.4 What the frame itself reveals [CODE + ARG]

Public by design:

- network tag, context, note-tree root (one of the last 100), two spent tags, two output commitments, fee;
- the encrypted notes;
- SHA3-256 of the header (enters the transcript only).

Leakage observations:

- **Root.** Reveals which recent anchor was used (timing metadata, as with Zcash anchors).
- **Tags.** Deterministic per note, as double-spend detection requires. Unlinkable to the leaf only if the in-circuit tag hash is PRF-like on a secret. I did not audit the tag derivation [NOT CHECKED].
- **Output commitments** H(opening, limbs(amount), 4). They hide the amount only if the opening has full entropy (wallet-derived / OS) [NOT CHECKED in depth].
- **Dummy second input.** The AIR enforces a nonzero amount for the first input and first output (`REAL`). The second input's Merkle-root check is gated by its amount: `when(p[ROOT+1]·a[32])`. So a zero-amount second input is a dummy and is not checked for membership. Nothing public reveals whether the second input is a dummy: its tag is still a constrained hash output. This is fine for privacy, but the reviewer should note it (section 5, F7).
- **Proof length.** Varies only with Merkle-path pruning, which depends on transcript-derived query indices, not on the witness. Field elements are fixed 8-byte encodings.
- **Quotient values at query points.** Q(x) is computable from opened chunk values. It is simulatable because t′(ωx) is masked as well (that is the reason for the factor 2 in the library's budget).

**ZK verdict:** enabled and correctly seeded for every committed oracle, with large margins. **Formally unproven** for this exact composition (section 6).

---

## 5. (D) Findings, severity and fixes

| ID | Severity | Finding | Fix |
|---|---|---|---|
| F1 | **Medium (claims / parameters)** | All quoted bit figures (128 / 108) are classical. Against a quantum attacker the generic soundness is about half (A8 ≈ 54, A9 ≈ 50), because Grover search over Fiat–Shamir retries is quadratic in every round and PoW bits count half. For a feature marketed as "post-quantum (experimental)" this is the most material honest caveat | State quantum figures next to classical ones. If ≥ 100 quantum bits is wanted under proven bounds: larger challenge field (degree ≥ 4 extension), more queries (about 40 at ρ = 2^−10) or more grinding, and ≥ 384-bit digests. That means new frames and a re-review |
| F2 | Low | Header binding (encrypted notes, context, network tag, withdrawal descriptor, via v[24..32]) is only through Fiat–Shamir. The AIR never references v[24..32] [CODE `air.rs`]. Any change re-randomises every challenge, so mauling a proof would mean forging a fresh one for the same statement. Ruling that out needs **simulation-extractability**, not just knowledge soundness. SE/UC-security is known for the abstract BCS construction in the ROM (Chiesa–Fenzi 2024/724) but has not been checked for this concrete transcript (Keccak `HashChallenger`, pattern seeding, hidden-codeword handling) | Have the reviewer confirm SE for this transcript. Note that adding a dummy AIR constraint would *not* help: the property needed is SE |
| F3 | Low | A9 has no margin: 100.99 by the calculator (2026 preprint bound), about 100.4 by peer-reviewed BCIKS20, 99.8 at m = 8 | Keep A9 off mainnet, which is the current state. Raise queries or PoW before any use |
| F4 | Info | "128 conjectured" is the hash cap. The capacity conjecture behind the algebraic terms is disproved in general (2025/2010, 2025/2046, 2026/782) | Headline the proven figure (about 108). Describe 128 as the hash-collision cap |
| F5 | Info | The proven 108.99 depends on a September 2026 preprint (2026/2056) that the calculator implements. With BCIKS20 alone it is 107.6 | Record which theorem the figure uses. Ask the reviewer to check the calculator's formulas against the papers |
| F6 | Info | Plonky3 is a **release candidate** (0.9.0-rc.2). Known advisories: CVE-2026-46654 (`MultiField32Challenger` transcript collisions; **not used here**, this config uses `SerializingChallenger64` + `HashChallenger`; listed affected ranges stop at 0.5.x). GHSA-3g92-f9ch-qjcm (`PaddingFreeSponge` is not collision resistant across *different input lengths*). The leaf hasher here is a padding-free Keccak sponge, but every leaf width is fixed by the verifier and pinned (table 3.1 row 10), so it is not exploitable as far as I can see. The listed range also stops at 0.5.2 | Track upstream. Move to a final release only with regenerated frames and a diff review of `p3-fri/hiding_pcs.rs`, `p3-uni-stark/verifier.rs`, `p3-challenger/fs`, `p3-merkle-tree/hiding_mmcs.rs` |
| F7 | Info (AIR, not a commitment issue) | The second input's Merkle-root constraint applies only when its amount sum is nonzero. A zero-amount input is an unchecked dummy whose tag is still recorded as spent. No value is created (the amount is 0) and colliding with a real tag needs a hash preimage. But this is a statement-level design choice the AIR reviewer should confirm | Confirm intent in SPEC; consider a test that a dummy cannot reproduce a victim's tag without the secret |
| F8 | Info (doc) | `testnet-unified.md` (around lines 440–442) says the transcript "is also what stops a proof being moved to another root, tag or fee". Root, tags, outputs and fee (v[0..24]) are actually **AIR constraints**. Only v[24..32] are transcript-only | Reword |
| F9 | Info | The verifier config uses a constant generator seed (safe for verifying). Reusing `configured()` to prove would make the masks predictable | Separate the verifier and prover configuration types so that misuse does not compile |

No critical or high-severity flaw found in `joint.rs` or in the transcript.

---

## 6. (E) What remains unproven, as checkable statements

1. **Repackaging lemma (3.3).** The RBR soundness bound of the stock hiding uni-STARK (DEEP-ALI + γ-power batched FRI) depends on the round-2 layout only through k (batched functions) and per-column degree bounds. Hence it holds for the joint layout with k = 111. *Check:* no step in 2024/1553 Thms 2–3 or the calculator's composition assumes the randomiser has its own commitment or its own noise codewords.
2. **Calculator fidelity.** `p3-security 0.9.0-rc.2` implements (a) the 2024/1553 RBR composition, (b) the 2026/2056 Johnson MCA bound, and (c) the 2025/2010 random-words query term, with the parameters in 3.2. *Check:* recompute the LDR terms by hand (my BCIKS20 recomputation gives 107.6 vs 108.99).
3. **Validity of 2026/2056 Theorem 5.12 / Eq. (88).** It is a recent preprint; the 108.99 depends on it (107.6 without it).
4. **Zero knowledge.** There is an efficient simulator for the proof, given the masks in 4.1, for 16 (resp. 14) queries, 2 trace opening points, 1 joint-matrix opening point, one FRI fold of arity 16 and a 128-coefficient final polynomial. In particular: (a) the trace masking with N = 1024 random rows covers {ζ, ωζ} ∪ queries ∪ ω·queries; (b) the chunk randomisation of HA24 §4.2 is correctly instantiated with the Plonky3 coset conventions (`shift = GENERATOR / domain.shift()`); (c) one shared set of 4 codewords plus R suffices when all matrices have equal height.
5. **Simulation-extractability / non-malleability** of this concrete Fiat–Shamir transcript (needed for F2), e.g. by mapping it onto the BCS construction analysed in 2024/724.
6. **Quantum soundness.** Apply the CMS19 QROM bound to this protocol, including PoW grinding, to get a concrete post-quantum bit level. My estimate is about 54 (A8).
7. **Hash assumptions.** The padding-free Keccak-f sponge (fixed-length) behaves as a random oracle / is collision-resistant at 128 bits. Keccak-256 behaves as a random oracle for Fiat–Shamir.
8. **AIR correctness** [NOT CHECKED here]. The 220 constraints enforce exactly the payment relation in SPEC.md: value conservation with 16-bit limbs and carries, membership of the first (and nonzero-amount second) input, tag derivation, output commitment form. Soundness of the proof system says nothing if the AIR is under-constrained.

---

## 7. References (with URLs)

Fetched or checked during this analysis:

- Diamond, Gruen, *On the Distribution of the Distances of Random Words*, ePrint 2025/2010. https://eprint.iacr.org/2025/2010 (summary page used: https://hackmd.io/@zkpunk/DG25)
- Crites, Stewart, *On Reed–Solomon Proximity Gaps Conjectures*, ePrint 2025/2046. https://eprint.iacr.org/2025/2046
- Krachun, Kazanin, Haböck, *Failure of proximity gaps close to capacity*, ePrint 2026/782. https://eprint.iacr.org/2026/782
- Kambiré, *Proximity Gaps Conjecture Fails Near Capacity over Prime Fields*, arXiv 2604.09724. https://arxiv.org/pdf/2604.09724
- Kominers, Thaler, Zheng, *The One-and-a-Half Johnson Bound Is Tight for Proximity Gaps of General Linear Codes*, ePrint 2026/1894. https://eprint.iacr.org/2026/1894.pdf
- Gao, Yang, Xu, Kan, *List-Decoding Counterexamples Yield Lower Bounds on MCA Error*, arXiv 2607.10572. https://arxiv.org/pdf/2607.10572
- Dao, Kominers, Thaler, *Reed-Solomon Codes Beyond Johnson*, ePrint 2026/2056 (the bound the calculator cites). https://eprint.iacr.org/2026/2056
- Atapoor, Delpech de Saint Guilhem, Al Kindi, *STARK-based Signatures from the RPO Permutation* (RBR soundness, Thms 2–3, as cited by Plonky3), ePrint 2024/1553. https://eprint.iacr.org/2024/1553
- Haböck, Al Kindi, *A note on adding zero-knowledge to STARKs*, ePrint 2024/1037. https://eprint.iacr.org/2024/1037
- Chiesa, Manohar, Spooner, *Succinct Arguments in the Quantum Random Oracle Model*, ePrint 2019/834. https://eprint.iacr.org/2019/834
- Chiesa, Fenzi, *zkSNARKs in the ROM with Unconditional UC-Security*, ePrint 2024/724. https://eprint.iacr.org/2024/724
- Plonky3 advisories: CVE-2026-46654, https://advisories.gitlab.com/cargo/p3-challenger/CVE-2026-46654/ ; GHSA-3g92-f9ch-qjcm, https://advisories.gitlab.com/cargo/p3-symmetric/GHSA-3g92-f9ch-qjcm/
- Least Authority, Plonky3 audit (listed only, not read): https://leastauthority.com/blog/audit-of-plonky3/

Standard references, cited from my own knowledge (not fetched this session):

- Ben-Sasson, Carmon, Ishai, Kopparty, Saraf, *Proximity Gaps for Reed–Solomon Codes* (BCIKS20), ePrint 2020/654. https://eprint.iacr.org/2020/654
- StarkWare, *ethSTARK Documentation*, ePrint 2021/582. https://eprint.iacr.org/2021/582
- Ben-Sasson, Bentov, Horesh, Riabzev, *Fast Reed–Solomon IOP of Proximity* (BBHR18), ECCC TR17-134. https://eccc.weizmann.ac.il/report/2017/134/
- Ben-Sasson, Goldberg, Kopparty, Saraf, *DEEP-FRI*, ePrint 2019/336. https://eprint.iacr.org/2019/336
- Ben-Sasson, Chiesa, Spooner, *Interactive Oracle Proofs* (BCS16), ePrint 2016/116. https://eprint.iacr.org/2016/116

---

## Appendix A: reproducing the calculator output

The crate was copied to `/tmp/pqscratch`. `p3-security = "=0.9.0-rc.2"` was added, along with a test module that calls `scheme()` and prints `conjectured_security_report` / `proven_security_report` / `legacy_security_report` term by term, for A8 (k = 111 and k = 143) and A9. Command: `cargo test --release --offline print_reports -- --nocapture`. The repository itself was not modified. The BCIKS20 recomputation is a few lines of Python using the formulas stated in 3.4 (ii′).
