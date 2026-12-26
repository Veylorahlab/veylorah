# Secret-scan exceptions

Scan: gitleaks 8.30.1, default rules, full history of all branches (`--log-opts=--all`).
Result before exceptions: 319 findings, all rule `generic-api-key`. Each was reviewed; none is a
live credential. Exceptions are listed one by one, by fingerprint, in `.gitleaksignore`.
No rule is disabled and no path is excluded.

| File | Findings | What it is |
|---|---|---|
| `tests/hash/tests-blake2b.txt` | 256 | BLAKE2b known-answer test vectors (hex inputs and digests) |
| `external/monero-oxide-veylorah/monero-oxide/src/tests/vectors/*.json` | 49 | Public transaction and ring test vectors of the upstream library |
| `external/monero-oxide-veylorah/monero-oxide/src/tests/transaction.rs` | 2 | Fixed test wallet keys of the upstream library's unit test |
| `tests/fuzz/cold-outputs.cpp`, `cold-transaction.cpp`, `signature.cpp` | 3 | Fixed throwaway keys used as fuzzing seeds (upstream fixtures) |
| `tests/functional_tests/wallet.py` | 2 | Expected keys of the deterministic functional-test wallet (public test seed) |
| `tests/unit_tests/base58.cpp` | 2 | Address-encoding test vector, in its original and its Veylorah-prefix encoding |
| `docs/URI_SCHEME.md` | 1 | Example view key in the documentation |
| `src/multisig/multisig_kex_msg.cpp` | 1 | Source line assigning a variable named `msg_privkey`; no key material |
| `contrib/veylorah/testnet-portable/evidence/portability_scan.txt` | 3 | Library names in a scan log (`...keyutils...: avx512-insns=0`) |
| `contrib/veylorah/mainnet-candidate/evidence/rebrand_remaining.tsv` | 1 | A quoted line of an upstream test file in a rename log |
| `docs/veylorah/SECRET-SCAN-EXCEPTIONS.md` | 1 | This table: the row describing the multisig source line |
| `.github/workflows/depends.yml` | 2 | Fingerprint of LLVM's public apt signing key, pinned so CI trusts only that key (one finding on `main` history, one on the `ci-verify-bootstrap-downloads` branch commit f31be2a) |
| `.github/workflows/release-windows-macos.yml` | 1 | The same public LLVM apt signing key fingerprint, pinned in the release workflow (first commit of that file only) |
| `tools/fcmp-vectors/baseline-0.5.5.txt` | 13 | Deterministic FCMP++ and multisig test-vector output (public key images and proof values from fixed seeds), recorded before the crypto-bigint 0.7 move to compare against |

All key-like values above are published test fixtures that also exist in the upstream
repositories. None controls funds on Veylorah mainnet or testnet, and none is a service credential.

Adding an exception: confirm the value is a fixture or a false positive, add its fingerprint to
`.gitleaksignore`, and add or update the row above in the same pull request.
