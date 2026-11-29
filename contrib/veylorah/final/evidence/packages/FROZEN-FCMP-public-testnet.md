# Veylorah frozen FCMP++ version

Owner decision (24 Nov 2026): Veylorah ships its **own frozen FCMP++/Carrot implementation**, based on this code.
It does **not** follow later changes to upstream Monero's beta or final v0.19 consensus.
Any later change to these components is a new Veylorah hard fork, decided by the owner.

| Component | Frozen at |
|---|---|
| Veylorah tree (this package) | commit `cba75ddf5371b26b5c634549c65f62aa1bfcf906` |
| Veylorah `src/` tree object | `459a4dc882759f6ee11e78eec9f42df0c11d5373` |
| Upstream base | Monero `v0.19.0.0-beta.3.1`, commit `d80596ad18110390b6ca97a77e29aba36f4644c9` |
| monero-oxide (FCMP++, Generalized Bulletproofs, divisors, helioselene, ed25519, FROST SA/L) | rev `31c26d96eaadbba910ffe3613ad8b4cf9c598a93`, vendored as `external/monero-oxide-veylorah` (tree `2d239547f348d12c74cf5d1fa4de2f9f013dd940`); only change: the fcmp++ `multisig` feature enables `rand_chacha` |
| crypto-bigint patch | kayabaNerve/crypto-bigint branch c-repr, commit `78352771313f1e9b8e48abe5ce30d50d6bdd291d` |
| fcmp_pp_rust Cargo.lock | sha256 `16e3dc812253b01a05153501bf09e6747a5b8331a87e6cefc2752e49390299b0` (`cargo build --locked`) |
| Submodules | external/gtest 52eb8108c5bd; external/mx25519 420ccc2f5012; external/randomx aaafe71322df; external/rapidjson 24b5e7a8b27f; external/supercop e887b2fb4bfc;  |
| Toolchain used | rustc 1.97.0 (2d8144b78 2026-07-07), gcc (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0 |

**Owner decisions recorded in this tree (25 Nov 2026):**
- `FULL_REWARD_ZONE_V17` = **300000** bytes, owner-approved (`VEYLORAH_FULL_REWARD_ZONE_V17_OWNER_APPROVED = 1`; `docs/veylorah/DECISION-FULL-REWARD-ZONE-V17.md`).
- Wallet: **two payments**. A wallet never spends pre-v17 and Carrot outputs in one transaction; when no single group can pay, the payment is sent as one transaction per group (one confirmation), and `sweep_all` sweeps each group separately.
- Full internal rename to Veylorah (wallet files, consensus byte strings and external names unchanged).

**Still open before mainnet activation:**
- Mainnet v17/v18 heights: target v17 ≈ 18300 (~Thu 10 Dec 2026 ~14:00 UTC), v18 = v17 + 720. They are re-estimated from the live tip at testnet sign-off (~Mon 7 Dec 2026) and only then set (`src/veylorah_upgrade_heights.h`; today `mainnet_activation_set = false`, so mainnet keeps the v16 rules).
- An independent review of the frozen Option A, FCMP++ and FCMP++ multisig code, plus frozen known-answer vectors. Not done: all testing so far is Veylorah internal engineering.

Included: FCMP++ multisig for legacy-format multisig accounts (FROST SA/L). Not supported: hardware wallets.
