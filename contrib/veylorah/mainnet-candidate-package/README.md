# CANDIDATE — FCMP++ NOT ACTIVE ON MAINNET; heights set at testnet sign-off; do not announce.

# Veylorah FCMP++ mainnet candidate

On mainnet, this build behaves exactly like the current H = 10000 miner-privacy release:
- the same genesis;
- the same funding allocations;
- miner privacy from block 10000;
- v17/v18 (FCMP++/Carrot) at unreachable placeholder heights.

Its purpose is the **mainnet replay on the owner's server after block 10000**. It is not a release.

| File | Purpose |
|---|---|
| `bin/` | entry points (wrappers that run `libexec/` with the libraries in `lib/`) |
| `libexec/`, `lib/` | executables (0 AVX-512 instructions, generic x86-64) and bundled shared libraries |
| `SHA256SUMS` | every file; a corruption check for use only after the archive itself has matched the separately delivered SHA-256 (`OPERATOR-GUIDE.md` §2). It does not authenticate the publisher |
| `SOURCE-HASH.txt`, `FROZEN-FCMP.md` | exact source (commit, trees, launch manifest) and the frozen FCMP++ components |
| `BUILD-INFO.txt`, `REQUIRES-GLIBC` | toolchain, flags, AVX-512 scan, build-ids, glibc requirement |
| `OPERATOR-GUIDE.md` | install side by side, backup, replay, systemd, verification, recovery, revert rule |
| `RELEASE-CHECK.md` | the release-check verification steps and the expected output |
| `tools/` | `replay-mainnet.sh`, `replay_compare.py`, `issuance.py` (mainnet replay harness); `release-check.py` and the frozen `launch-manifest.json` |

Start with `OPERATOR-GUIDE.md` §2.
