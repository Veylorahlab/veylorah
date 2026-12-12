# FCMP++ ACTIVATING RELEASE — mainnet v17 at block 24000 (expected ~Thu 17 – Fri 18 Dec 2026), v18 at 24720.

# Veylorah FCMP++ mainnet release

This release **activates FCMP++ and Carrot on Veylorah mainnet**:
- v17 (FCMP++/Carrot) at block **24000**, expected around Thu 17 – Fri 18 December 2026;
- v18 (FCMP++ only; ring-signature spends are refused) at block **24720**, about one day later.

Every node, pool and wallet must run this release **before block 24000**. A node still on an older
release when block 24000 arrives will no longer follow the network. Until block 24000 this release
follows exactly the same rules as the current H = 10000 miner-privacy release (same genesis, same
funding allocations, miner privacy from block 10000), so upgrading early is safe.

Wallets and services that still build ring-signature transactions stop working at block 24720:
exchanges, pools and payment services must be on this release by then at the latest.

Carrot uses the same address-derivation constants as Monero. Do not restore a Monero wallet seed in
Veylorah: the same seed would give the same addresses and view keys on both chains and link them.
Always create a fresh Veylorah wallet.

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
