# Rust dependency advisories (cargo-audit, RustSec database of 30 Nov 2026)

Two lockfiles exist. Only the first one builds the node and wallets.

## `src/fcmp_pp/fcmp_pp_rust/Cargo.lock` (shipped: linked into veylorahd and the wallets)

Unchanged by this review (sha256 `16e3dc812253b01a05153501bf09e6747a5b8331a87e6cefc2752e49390299b0`).

| Advisory | Crate | Status |
|---|---|---|
| RUSTSEC-2026-0620 | curve25519-dalek 4.1.3 (AVX-512 backend) | Open in the lockfile; mitigated by build rules. The affected backend is only compiled by a nightly/dev compiler. CMake refuses such a compiler and pins Cargo to the checked one; `build.rs` enforces the same for a direct `cargo build`; the sanitizer build forces the serial backend. Fix by upgrade needs curve25519-dalek 5.1, a cryptographic major upgrade: separate review. |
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

Remaining: RUSTSEC-2026-0620 (curve25519-dalek) and RUSTSEC-2026-0387 (crypto-bigint), as above.

## RUSTSEC-2026-0620 (curve25519-dalek): upgrade to 5.x evaluated, not done

Reviewed on branch `testnet-unified`, December 2026, against curve25519-dalek 5.1.1 (the
latest release; the advisory lists `>= 5.1.0` as patched). Every Rust lock file in the tree
still has curve25519-dalek 4.1.3: `src/veylorah_rust` (the one static library the programs
link), `src/fcmp_pp/fcmp_pp_rust`, `src/pq/pq_rust`, `tools/fcmp-vectors`,
`external/checkct-0.7/checkct`, `external/monero-oxide-veylorah` and the unused
`external/crypto-bigint-veylorah/checkct`. Nothing in the tree was changed for this.

What the advisory is about: wrong results of scalar multiplication on an attacker-chosen
point in the AVX-512 backend only. In 4.1.3 that backend is compiled only by a nightly
compiler and then chosen at run time on a processor with `avx512ifma` and `avx512vl`. The
serial and AVX2 backends are not affected. The build rules described above (CMake refuses a
nightly or dev compiler, `build.rs` does the same for a direct `cargo build`, the sanitizer
build forces the serial backend) keep the affected backend out of every build of the node
and wallets. cargo-audit still reports the advisory, because it matches the version.

Why 5.x cannot be dropped in:

1. curve25519-dalek 5 implements `ff`/`group` **0.14**, uses `digest` **0.11** and
   `rand_core` **0.10** (and needs Rust 1.85). Everything above it in the FCMP++ stack is on
   `ff`/`group` 0.13, `digest` 0.10 and `rand_core` 0.6: both dalek-ff-group forks,
   ciphersuite 0.4.2, modular-frost 0.11.1 and dkg 0.6.1 (from crates.io), and the
   vendored ec-divisors, helioselene, generalized-bulletproofs, fcmps and FCMP++ crates.
2. dalek-ff-group 0.5 does not wrap the scalar: it re-exports `curve25519_dalek::Scalar` as
   its own `Scalar` and relies on curve25519-dalek 4's `ff` 0.13 implementation for it. With
   5.x that type implements the 0.14 traits instead, so it is no longer a `PrimeField` for
   any crate above. Building `external/dalek-ff-group-veylorah` against 5.1.1 (in a scratch
   copy) stops with 14 errors: `Scalar: PrimeField` and `Scalar: PrimeFieldBits` not
   satisfied, `EdwardsPoint`/`RistrettoPoint` not `group::Group` (0.13), `Sha512` (digest
   0.10) not accepted where 5.x wants a digest 0.11 hash, and `identity`, `generator` and
   `to_bytes` not found on the point types.
3. `x25519-dalek` 2.0.1, used by the post-quantum notes (`src/pq/pq_rust`), requires
   curve25519-dalek 4; the release for 5.x is x25519-dalek 3.0.0.

An upgrade therefore means one of:

- moving the whole FCMP++ stack to `ff`/`group` 0.14 and `rand_core` 0.10, which also means
  forking the crates.io crates named above; or
- turning dalek-ff-group's `Scalar` (and the point types) into wrappers that keep the 0.13
  traits on top of curve25519-dalek 5, which changes dalek-ff-group's public API and every
  crate that uses its `Scalar` as the curve25519-dalek type (the FCMP++ C interface, the
  vendored monero-oxide crates, ec-divisors' scalar decomposition), plus x25519-dalek 3 in
  the PQ crate.

Either is a cryptographic refactor of consensus-critical and wallet proving code, to be
done and reviewed on its own, with `tools/fcmp-vectors` (byte-identical proofs),
`fcmp_pp_rust`'s tests, the multisig tests, `tools/c-abi-check` and the constant-time drivers
as the acceptance checks. Until then the advisory stays open and mitigated by the build
rules.
