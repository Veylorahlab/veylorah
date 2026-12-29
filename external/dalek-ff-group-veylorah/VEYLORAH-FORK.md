# Veylorah fork of dalek-ff-group 0.5.0

Upstream: https://github.com/serai-dex/serai/tree/develop/crypto/dalek-ff-group
Source: the dalek-ff-group 0.5.0 release as published on crates.io (`src/`, `LICENSE`,
`README.md`, and `Cargo.toml.orig` as `Cargo.toml`).

Why this exists: no release of dalek-ff-group builds on crypto-bigint 0.7, and crypto-bigint
0.5.5 is affected by RUSTSEC-2026-0387. No release builds on curve25519-dalek 5 either, and
curve25519-dalek 4.1.3 is affected by RUSTSEC-2026-0620. Two releases of dalek-ff-group are in Veylorah's
dependency graph, and both are forked: 0.5.0 (the FCMP++ crates and modular-frost) in
`external/dalek-ff-group-veylorah` and 0.4.6 (ciphersuite 0.4.2) in
`external/dalek-ff-group-0.4-veylorah`. Their `src/field.rs` is the same file before and
after the changes below.

The package name and version are unchanged so that `[patch.crates-io]` substitutes it for the
published crate.

## Veylorah changes (keep this list complete)

1. `Cargo.toml`: crypto-bigint `0.5` -> `0.7.12`, with its `subtle` feature (the `subtle`
   trait implementations are optional in 0.7).
2. `src/field.rs`, the only source file changed:
   - `Residue` / `ResidueParams` / `impl_modulus!` -> `ConstMontyForm` / `ConstMontyParams` /
     `const_monty_params!`.
   - `reduce` (used by `random`, `wide_reduce`, `from_uniform_bytes`) reduces the 512-bit value
     by the 256-bit modulus directly with `Uint::rem`, which is constant time in the value. It
     previously reduced by the modulus widened to 512 bits and truncated.
   - `wrapping_div` takes a `NonZero` divisor; `invert` returns a `CtOption`
     (`expect_copied` in constants); `to_le_bytes` returns an `EncodedUint`; `is_odd` and
     `ct_lt` return or need conversion to `subtle` types; `concat` takes its halves in the
     other order (test only).

3. curve25519-dalek `4.1` -> `5.1.1` (RUSTSEC-2026-0620). curve25519-dalek 5 implements
   `ff`/`group` 0.14, while ciphersuite 0.4.2, modular-frost 0.11.1, dkg 0.6.1 and every
   vendored FCMP++ crate use 0.13, so this crate now carries the 0.13 implementations itself:
   - `Scalar` was `pub use curve25519_dalek::Scalar`. It is now
     `#[repr(transparent)] pub struct Scalar(pub curve25519_dalek::Scalar)`, implementing `Field`,
     `PrimeField`, `PrimeFieldBits` and `FromUniformBytes<64>` (0.13) with curve25519-dalek
     4.1.3's definitions (wide reduction of 64 bytes for `random`, the same Tonelli-Shanks
     constant for `sqrt`, `sqrt_ratio_generic`, the same constants; the constants are read from
     curve25519-dalek 5's own 0.14 implementation). It also has curve25519-dalek 4.1's inherent
     API with the same results: `ZERO`, `ONE`, `from_bytes_mod_order`,
     `from_bytes_mod_order_wide`, `from_canonical_bytes`, `random`, `hash_from_bytes`,
     `from_hash` (taking a `digest` 0.10 hash, as before), `to_bytes`, `as_bytes`, `invert`
     (inverse of zero is zero), arithmetic on owned and borrowed operands, `From<u8..u128>`,
     `Sum`, `Product`, `Index<usize>`, `Hash`, `Default`, and `Debug` printing the inner value.
     It dereferences to the curve25519-dalek scalar.
   - `RistrettoPoint` was `pub use curve25519_dalek::RistrettoPoint`. It is now a wrapper
     like `EdwardsPoint`, made by the same macro.
   - Both point types: `Group::double` is curve25519-dalek's doubling (reached through its 0.14
     `Group`), `GroupEncoding::to_bytes` is `compress().to_bytes()`, and multiplication takes the
     wrapped `Scalar`. These are what curve25519-dalek 4.1.3's 0.13 implementations did.
   - `Cargo.toml`: curve25519-dalek with its `group` feature instead of `digest` and
     `group-bits`, and `group` 0.14 as `group_014`, only to read the scalar constants.
     `rust-version` 1.85, as curve25519-dalek 5 requires.

   The vendored crates compile against this unchanged. `tools/fcmp-vectors` (byte-identical
   proofs, signatures, tree hashes and arithmetic against the 0.5.5 build) and the tests of
   `src/fcmp_pp/fcmp_pp_rust` and the FCMP++ workspace are the acceptance checks.

Apart from 3, no public item is added, removed or renamed. `FieldElement::from_u256` still takes
`&crypto_bigint::U256`, which is now the 0.7 type. `FieldElement` is still a
`#[repr(transparent)]` wrapper around four limbs holding the value in Montgomery form with
R = 2^256, so its size, alignment and in-memory encoding are unchanged
(`tools/fcmp-vectors` checks this against the 0.5.5 build).

## Tests

`CARGO_TARGET_DIR=/tmp/dalek-ff-group-target cargo test --release` in this directory.
