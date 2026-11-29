# CANDIDATE — FCMP++ NOT ACTIVE ON MAINNET; heights set at testnet sign-off; do not announce.

# Veylorah frozen FCMP++ version (mainnet candidate)

Owner decision (24 Nov 2026): Veylorah ships its **own frozen FCMP++/Carrot implementation**, based on this code. It does **not** follow later changes to upstream Monero's beta or final v0.19 consensus. Any later change to these components is a new Veylorah hard fork, decided by the owner.

| Component | Frozen at |
|---|---|
| Veylorah tree (this package) | commit `cba75ddf5371b26b5c634549c65f62aa1bfcf906` |
| Veylorah `src/` tree object | `459a4dc882759f6ee11e78eec9f42df0c11d5373` |
| Upstream base | Monero `v0.19.0.0-beta.3.1`, commit `d80596ad18110390b6ca97a77e29aba36f4644c9` |
| monero-oxide | rev `31c26d96eaadbba910ffe3613ad8b4cf9c598a93`, vendored as `external/monero-oxide-veylorah`; only change: the fcmp++ `multisig` feature enables `rand_chacha` |
| fcmp_pp_rust Cargo.lock | sha256 `16e3dc812253b01a05153501bf09e6747a5b8331a87e6cefc2752e49390299b0` |
| Toolchain used | rustc 1.97.0 (2d8144b78 2026-07-07), gcc (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0 |

**On mainnet this candidate keeps today's rules:** genesis, the six-year funding allocations and the miner-privacy upgrade at block 10000 are those of the H = 10000 release. v17/v18 are at the unreachable placeholder heights 400000000 / 400000720 (`mainnet_activation_set = false`), so FCMP++/Carrot cannot activate.

**Owner decisions recorded (25 Nov 2026):** `FULL_REWARD_ZONE_V17 = 300000` (approved); wallet "two payments" (never mixes pre-v17 and Carrot inputs); full internal rename.

**Still open before any mainnet activation:**
- v17/v18 heights: target v17 ≈ 18300 (~Thu 10 Dec 2026 ~14:00 UTC), v18 = v17 + 720. They are re-estimated from the live tip at testnet sign-off (~Mon 7 Dec 2026) and set in a new build. **This package can never activate them.**
- An independent review of the frozen FCMP++, Option A and FCMP++ multisig code, plus frozen known-answer vectors. Not done: all testing so far is Veylorah internal engineering.
