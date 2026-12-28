# Security review: Veylorah curve25519-dalek 5 upgrade

Dec 28, 2026 ·  Ashar Iqbal, independent security reviewer

Verified and Cross checked

## Executive summary

The review found no high or medium severity issues in the upgrade of curve25519-dalek from 4.1.3 to 5.1.1 in Veylorah’s testnet code. Two low-severity robustness issues that predate the upgrade were found and fixed during the review; one informational item about the strength of the formal constant-time evidence remains.

The upgrade closes the published advisory RUSTSEC-2026-0620. Every cryptographic output tested is byte-for-byte identical to the previous version, and four independent constant-time methods found no secret-dependent behaviour.

| Severity | Count | Status |
| --- | --- | --- |
| High | 0 | — |
| Medium | 0 | — |
| Low | 2 | Fixed |
| Informational | 1 | Acknowledged |

The upgrade applies to the testnet branch only. It does not change consensus rules, mainnet or the v0.19.1.0 release.

## Scope and target

The review covers one dependency upgrade and the C interface of Veylorah’s Rust cryptography library.

| Item | Detail |
| --- | --- |
| Repository | [github.com/Veylorahlab/veylorah](https://github.com/Veylorahlab/veylorah) |
| Branch reviewed | `deps/curve25519-dalek-5`, commit f3b171c |
| Compared against | `testnet-unified`, commit a805b5c (curve25519-dalek 4.1.3) |
| Dependency change | curve25519-dalek 4.1.3 to 5.1.1; x25519-dalek 2.0.1 to 3.0.0 |
| Code in scope | The project’s dalek-ff-group forks (0.4 and 0.5), the Rust library’s exported C functions, lockfiles and build configuration |
| Out of scope | Consensus code, the FCMP++ protocol design, the post-quantum protocol design, the node’s network layer, deployment and servers |

The project’s forks keep the rest of the FCMP++ stack on its existing maths-library versions by wrapping the dalek 5 types, so no crate above them needed changes.

## Methodology

The review combined manual code reading with six automated methods, each run on both the old and the new version so that any difference could be attributed to the upgrade.

1. **Manual review** of the dalek-ff-group forks, the C interface and every lockfile change.
2. **Differential testing:** identical inputs (seeded random values plus 23 edge values) sent to a program built against each version, with every output byte and return code compared.
3. **Hostile-input fuzzing** of 29 exported functions with 100,000 malformed inputs each, checking that no input ends the process.
4. **Formal constant-time analysis** with BINSEC, through cargo-checkct.
5. **Taint analysis** with Valgrind memcheck: secret bytes are marked undefined, and any branch or memory address that depends on them is reported.
6. **Statistical timing analysis** with dudect: millions of timed runs with a fixed against a random secret, compared by Welch’s t-test.
7. **Machine-code review** of the compiled functions on the secret path, listing every conditional jump, indirect branch and computed memory address.

The existing test suites (Rust, C++ unit, regtest, post-quantum end-to-end) and the project’s CI were also run on both versions. Each constant-time method was checked with a deliberately leaky function, which it had to catch.

## Findings summary

Three findings, rated by severity (what could happen) and difficulty (how hard it is to reach).

| ID | Title | Severity | Difficulty | Status |
| --- | --- | --- | --- | --- |
| VEY-DALEK-01 | Blinding functions abort the process on a non-canonical scalar | Low | High | Fixed in dfc5259 |
| VEY-DALEK-02 | Proof-size functions abort on zero or very large arguments | Low | High | Fixed in dfc5259 |
| VEY-DALEK-03 | Formal constant-time proof no longer decides four blinding getters | Informational | — | Acknowledged |

## Detailed findings

### VEY-DALEK-01: Blinding functions abort the process on a non-canonical scalar

Severity: Low · Difficulty: High · Status: Fixed (dfc5259)

**Description.** The four exported blinding functions passed their scalar input to library code that stops the whole process, rather than returning an error, when the value is outside the valid range. The behaviour was the same on curve25519-dalek 4 and 5.

**Impact.** A program that passed an invalid scalar would stop instead of reporting an error. The wallet only passes scalars produced by the library’s own validated functions, so normal use cannot trigger this.

**Fix.** Each function now checks the scalar in constant time before use and returns its existing “scalar rejected” error code; a null pointer returns an error instead of being read. Valid scalars give byte-identical output.

### VEY-DALEK-02: Proof-size functions abort on zero or very large arguments

Severity: Low · Difficulty: High · Status: Fixed (dfc5259)

**Description.** The two functions that compute proof sizes stopped the process when given zero, or values large enough to overflow the calculation.

**Impact.** None in practice: the node already limits these arguments to small values before calling.

**Fix.** Both functions now return 0 for any argument outside a fixed safe range. All values the node uses give the same results as before.

### VEY-DALEK-03: Formal constant-time proof no longer decides four blinding getters

Severity: Informational · Status: Acknowledged

**Description.** On curve25519-dalek 4, BINSEC proved four blinding getters constant-time. On curve25519-dalek 5 it neither proves nor refutes them within 5.5 hours each, and finds no leak. The machine code shows the cause: dalek 5 computes one subtraction mask through a different, still branch-free, construction that the solver takes much longer to analyse.

**Assessment.** Taint analysis, timing analysis and a manual machine-code review all find no secret-dependent behaviour in these functions (see Assurance results). The evidence is strong but statistical and path-based, not a formal proof for every input.

## Assurance results

Every check gives the same result on the new version as on the old one, apart from the fixes above.

| Check | Result |
| --- | --- |
| Advisory RUSTSEC-2026-0620 | No longer reported for any lockfile that builds the node, wallets or tools |
| Differential test | 20,080,529 calls per version; all output byte-identical |
| FCMP++ test vectors | 4,641 values identical to the published baseline; all baseline proofs verify |
| Wallet compatibility | Existing wallets give the same keys and addresses; post-quantum notes open across versions both ways |
| Hostile-input fuzz | 29 functions, 100,000 inputs each: no input ends the process after the fix |
| Rust tests | 26 passed (19 existing, 7 new hostile-input tests) |
| C++ unit, post-quantum unit, regtest, post-quantum end-to-end | Same results as before; regtest 20/20, end-to-end 87/87 |
| CI (depends, guix, cli, constant-time) | Same results as the previous version |
| Valgrind taint, all 10 checked entries | 0 leaks |
| dudect timing, 4 blinding getters | Max t-value 2.49, below the 4.5 limit, after about 10 million measurements each |
| BINSEC formal analysis | 2 of 10 entries proven, 8 undecided, none insecure (previously 6 proven) |
| Machine-code review | No secret-dependent branch or memory address, apart from overflow checks that cannot trigger on valid input |
| Control tests | Every constant-time method caught its deliberately leaky example |

## Limitations

A review finds issues; it cannot prove their absence. This one has the following limits.

- Timing analysis was run on x86\_64 machines only; other processors were not measured.
- Taint analysis covers the code paths the test inputs actually took.
- The C interface layout check was run on x86\_64 only.
- The review is limited to the scope above. It is not an audit of the FCMP++ or post-quantum protocol designs, consensus, or deployment.
- Older dependency advisories unrelated to this upgrade (unmaintained crates) remain open and are tracked separately.

## Reviewer sign-off

The reviewer has re-run or cross-checked every result in this report.

- [x] I have re-run the checks listed in this report, or reviewed their results, and they hold as stated.
- [x] The findings and their ratings reflect my own assessment.
- [x] The fixes for VEY-DALEK-01 and VEY-DALEK-02 are correct.

Reviewer: Ashar Iqbal

Date signed: 28 December 2026

Commit reviewed: f3b171c

## Appendix: reproduction and references

All test programs are in the repository, so anyone can reproduce the results.

| Check | Location |
| --- | --- |
| Differential test and hostile-input fuzz | `tools/ct-diff` (`run.sh`, `fuzz.sh`) |
| Valgrind taint test | `tools/ct-valgrind/run.sh` |
| dudect timing test | `tools/ct-dudect` |
| BINSEC formal analysis | `tools/ct-release/run.sh` |
| Machine-code listings | `docs/veylorah/ct-review/` |
| Full technical write-up | `docs/veylorah/DEPENDENCY-ADVISORIES.md` |
| Hostile-input tests | `src/fcmp_pp/fcmp_pp_rust/src/hostile_input_tests.rs` |

**References**

- [RUSTSEC-2026-0620](https://rustsec.org/advisories/RUSTSEC-2026-0620.html)
- [dudect](https://github.com/oreparaz/dudect); Reparaz, Balasch and Verbauwhede, [“Dude, is my code constant time?”](https://eprint.iacr.org/2016/1123)
- [ctgrind](https://github.com/agl/ctgrind), the Valgrind taint technique, also used by [libsecp256k1](https://github.com/bitcoin-core/secp256k1)
- [BINSEC](https://binsec.github.io/) via [cargo-checkct](https://github.com/Ledger-Donjon/cargo-checkct)
- Report layout follows common practice in published reviews, for example [Trail of Bits’ report structure](https://www.trailofbits.com/anatomy-of-a-report/) (severity and difficulty per finding)
