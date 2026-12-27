# Veylorah fork of monero-oxide

Upstream: https://github.com/monero-oxide/monero-oxide
Pinned upstream revision: 31c26d96eaadbba910ffe3613ad8b4cf9c598a93 (the revision Monero
v0.19.0.0-beta.3.1 pins in src/fcmp_pp/fcmp_pp_rust/Cargo.toml).

Imported from the cargo git checkout of that revision. Not imported: `audits/` and `media/`
(documentation only, not part of any crate).

`src/fcmp_pp/fcmp_pp_rust/Cargo.toml` uses these crates through `path` dependencies; nothing is
fetched from the upstream git repository any more.

## Veylorah changes (keep this list complete)

1. `monero-oxide/ringct/fcmp++/Cargo.toml`: the `multisig` feature also enables the optional
   `rand_chacha` dependency. Upstream bug at the pinned revision: `sal/multisig.rs` and
   `sal/legacy_multisig.rs` import `rand_chacha` unconditionally, so `--features multisig` did
   not compile. No source file is changed.

2. crypto-bigint 0.5.5 -> 0.7.12 (RUSTSEC-2026-0387). No release of these crates or of
   dalek-ff-group builds on 0.7, so:
   - `Cargo.toml`: `[patch.crates-io]` replaces dalek-ff-group 0.5.0 and 0.4.6 with the forks in
     `external/dalek-ff-group-veylorah` and `external/dalek-ff-group-0.4-veylorah` (each has its
     own `VEYLORAH-FORK.md`).
   - `crypto/helioselene` (`Cargo.toml`, `src/field/mod.rs`, `src/field/verified/{mod,red,invert}.rs`):
     renamed crypto-bigint functions (`sbb` -> `borrowing_sub`, `mac` -> `carrying_mul_add` with
     its arguments reordered, `mul_wide` / `square_wide` -> `widening_mul` / `widening_square`,
     `const_rem` -> `rem`, `as_limbs_mut` -> `as_mut_limbs`), `to_le_bytes` returning an
     `EncodedUint`, and tests which no longer use crypto-bigint's `Random`, `Concat` and
     `checked_rem`.
   - `crypto/divisors/src/lib.rs`: `DynResidue` -> `FixedMontyForm` for the constants in `to_xy`.
   - `monero-oxide/ed25519/src/point.rs`: `Residue` -> `ConstMontyForm` in Elligator 2.
   - `monero-oxide/primitives/Cargo.toml`: the crypto-bigint dependency, which only pinned a
     minimum version for dalek-ff-group, is removed.
3. `crypto/helioselene/src/field/verified/{mod,red,invert}.rs`: carries and borrows are produced
   as words by two new helpers, `overflowing_add` and `overflowing_sub`, both built on
   crypto-bigint's `Limb::carrying_add`, in place of the `bool` returned by
   `Word::overflowing_add` / `Word::overflowing_sub` being converted with `Word::from`.
   `add_with_bounded_overflow`, `sub_with_bounded_overflow`, `red256`, `red512` and `invert` use
   them. Results are identical for every input. This is the only change to arithmetic, and it is
   inside the code Veridise verified, whose proofs covered the previous text.
4. `Cargo.toml`: release and bench builds compile crypto-bigint, ctutils and cmov with
   `overflow-checks = false`. crypto-bigint 0.7 states that its constant-time behaviour assumes
   that setting; the workspace turns overflow checks on for every other crate, as before.
5. `crypto/helioselene`: a `checkct` feature, off by default and enabled only by the
   constant-time drivers in `external/checkct-0.7`. It adds `src/field/verified/checkct.rs`,
   public functions which each call one private function and do nothing else
   (`overflowing_add`, `overflowing_sub`, `add_with_bounded_overflow`,
   `sub_with_bounded_overflow`, `red256` (see 6), `red512`), re-exported as `helioselene::checkct`.
   `sub_with_bounded_overflow` in `invert.rs` became `pub(super)` so that module can call it.
   Without the feature the crate compiles exactly as before.
6. `crypto/helioselene/src/field/verified/{red,checkct}.rs`: `red256`, the last step of `red512`,
   builds the mask of its input's highest bit through `core::hint::black_box`. Built from the bit
   directly, the compiler turned the masked addition into a branch on that bit (x86_64 `test`/`js`,
   aarch64 `tbnz`) when the function is compiled on its own; `red512` as a whole was already
   constant time. The mask has the same value, so the arithmetic is unchanged. `red256` is
   `pub(super)` (visible in `field::verified` only, no other crate or module can call it) and has
   an entry in the `checkct` module again, with its driver in `external/checkct-0.7`.

7. curve25519-dalek 4 -> 5.1.1 (RUSTSEC-2026-0620), with the dalek-ff-group forks wrapping its
   scalar (see their `VEYLORAH-FORK.md`):
   - every `Cargo.toml` of the workspace that names curve25519-dalek (the top-level library,
     `ed25519`, `ringct/mlsag`, `ringct/clsag`, `ringct/borromean`, `ringct/bulletproofs` and its
     generators, `wallet`) asks for `5.1.1`. No feature changes.
   - `ringct/bulletproofs/src/{original/inner_product,plus/weighted_inner_product}.rs`:
     `Scalar::batch_invert` is called `Scalar::invert_batch_alloc` in curve25519-dalek 5.
   - `ringct/clsag/src/multisig.rs` and `wallet/src/send/multisig.rs` (multisig, not used by
     Veylorah): dalek-ff-group's `Scalar` is no longer curve25519-dalek's, so values crossing
     between the two are wrapped (`dalek_ff_group::Scalar(x)`) or unwrapped (`.0`), and
     `to_bytes`/`to_repr` on curve25519-dalek types are spelled `compress().to_bytes()` and
     `to_bytes()`, the definitions curve25519-dalek 4's `group` traits had. `wallet` gains an
     optional dalek-ff-group dependency for its `multisig` feature.
   The crates the node links (`ed25519`, `primitives`, the FCMP++ crates and `crypto/*`) compile
   unchanged apart from the version in `ed25519/Cargo.toml`.

Outputs are unchanged by 2, 3, 4, 5, 6 and 7: `tools/fcmp-vectors` at the repository root compares field
and curve arithmetic, hash to point, tree hashes, FCMP++ proofs and multisig signatures byte for
byte against the build before these changes. FCMP++ multisig uses the upstream
`sal::legacy_multisig::SalLegacyAlgorithm` unchanged.

## Updating

Replace the tree with the new upstream revision, re-apply the list above, update this file and
`src/fcmp_pp/fcmp_pp_rust/Cargo.lock`, then run
`cargo test --release -- msig` in `src/fcmp_pp/fcmp_pp_rust` and `cargo test --release` in
`tools/fcmp-vectors`.
