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
