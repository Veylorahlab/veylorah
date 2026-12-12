# Veylorah in-tree copy of crypto-bigint 0.5.5

Source: https://github.com/kayabaNerve/crypto-bigint, branch `c-repr`, commit
78352771313f1e9b8e48abe5ce30d50d6bdd291d. That commit is crypto-bigint v0.5.5 (upstream
395bb17) plus one change, `#[repr(C)]` on `Uint`, `Residue` and moduli made by
`impl_modulus!`. It is the revision `src/fcmp_pp/fcmp_pp_rust` previously fetched through
`[patch.crates-io]` with a git dependency.

Imported with `git archive` of that commit. Not imported: `.github/` (upstream CI).

Both `src/fcmp_pp/fcmp_pp_rust` and `external/monero-oxide-veylorah` use this copy through
`[patch.crates-io]` path dependencies, so tests in either workspace run the arithmetic the wallet
ships.

## Why it is in the tree

RUSTSEC-2026-0387 (crypto-bigint, 2026-10-23): operations meant to be constant-time could branch
on secret values, depending on compiler and target CPU. Upstream lists `>= 0.7.6` as patched and
no patched 0.5.x release. The 0.7.6 fixes change code that does not exist in 0.5.5
(`montgomery_multiply_inner`, `word::borrowing_sub`), so they cannot be copied across. Keeping the
crate here lets Veylorah verify the compiled 0.5.5 code and fix it where needed.

Wallet path that reaches it with a secret: the private blinding scalar `c_blind` →
`CBlind::new` → derived point → `ec-divisors` `to_xy` → dalek-ff-group `FieldElement`
multiplication → `Residue::mul` (Montgomery multiplication) in this crate.

Second path (subtraction): `generate_helios_branch_blind` → `HelioseleneField::random(OsRng)` →
`wide_reduce` → final reduction with `U256::sbb` on a value derived from the random bytes. The
modulus is public; the value is a private proof blind. The Selene branch blind takes the same
route through dalek-ff-group `FieldElement::random`.

Both paths are confirmed at source level only. Neither has been shown to branch on secret data in
a shipped binary, and neither involves the long-term spend key.

## Veylorah changes (keep this list complete)

1. `checkct/`: constant-time verification drivers (cargo-checkct + BINSEC). Not part of the
   crate; nothing in `src/` is changed.

No arithmetic in `src/` is modified. Any fix must be listed here, must pass `checkct/` and the
FCMP++ test vectors, and must be reviewed before mainnet wallet sign-off.

## Advisory tracking

`cargo audit` does not check path dependencies, so it will not report advisories for this copy.
Check https://rustsec.org/packages/crypto-bigint.html when updating, and record each advisory
and its status here.

| Advisory | Status |
|---|---|
| RUSTSEC-2026-0387 | **Accepted for the x86-64 Linux release, other targets unvalidated.** Secret proof blinds reach Montgomery multiplication and `sbb` (see above). Recorded for the FCMP++ activating release (commit 459d7f5, package build 12 Dec 2026): the release packaging runs the branch scanner on every shipped x86-64 executable and refuses the package if the known branch-selected reduction pattern is present; all three (`veylorahd`, `veylorah-wallet-cli`, `veylorah-wallet-rpc`) passed with the pattern absent, and the Rust library is built with `-x86-cmov-converter=false` (recorded in `BUILD-INFO.txt`). The security sign-off (issue #76) accepted this. Not yet recorded: a cargo-checkct/BINSEC result for the shipped build. aarch64, Windows and macOS builds are **not validated**. The full fix is the separate crypto-bigint 0.7 upgrade. A dependency change must keep the `#[repr(C)]` layouts the C interface needs and pass the FCMP++ proof vectors and cross-version verification tests. A passing `cargo audit` or proof test does not show constant-time behaviour. |

## Constant-time checks

`checkct/` holds three drivers, built with the release settings the wallet uses
(`opt-level = 3`, `codegen-units = 1`, `lto = "thin"`, `overflow-checks = true`):

- `driver`: `Residue` mul, square, add, sub, neg, Montgomery conversion; `Uint` `mul_wide`,
  `square_wide`, `add_mod`, `sub_mod`; `DynResidue` mul.
- `dalek_field`: dalek-ff-group `FieldElement` random, mul, square, add/sub/neg, invert, sqrt,
  `to_repr`/`is_odd`.
- `helioselene_field`: `HelioseleneField` random, mul, square, add/sub/neg, invert, sqrt,
  `to_repr`.

Run locally (needs binsec >= 0.11 and cargo-checkct; the drivers build with the nightly in
`checkct/rust-toolchain.toml`):

    cargo checkct run -d external/crypto-bigint-veylorah --checks control-flow,memory-access

CI runs the same through `.github/workflows/constant-time.yml`.

Coverage limits: cargo-checkct supports `x86_64-unknown-linux-gnu` but not aarch64, Windows or
macOS object formats. Apple Silicon (aarch64) release builds are not covered by these checks and
need a separate argument (disassembly review of the release static library, or timing tests such
as `dudect/` on the hardware).

## Updating

Replace the tree with the new revision (keep `checkct/` and this file), re-apply the list above,
run `cargo update -p crypto-bigint` in `src/fcmp_pp/fcmp_pp_rust` and
`external/monero-oxide-veylorah`, then run the checks and the FCMP++ tests.
