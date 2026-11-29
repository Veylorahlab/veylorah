# Decision note: `FULL_REWARD_ZONE_V17` (v17 minimum penalty-free zone)

**Status: DECIDED 25 Nov 2026: 300,000.**

The owner chose 300000 bytes. `VEYLORAH_FULL_REWARD_ZONE_V17 = 300000` and `VEYLORAH_FULL_REWARD_ZONE_V17_OWNER_APPROVED = 1` are set in `src/cryptonote_config.h`, and `PINNED_ZONE_V17` in `tests/unit_tests/veylorah_v17_params.cpp` pins the same value. The analysis below is kept as the record of the decision.

| | |
|---|---|
| Constant | `VEYLORAH_FULL_REWARD_ZONE_V17` in `src/cryptonote_config.h` (feeds `CRYPTONOTE_BLOCK_GRANTED_FULL_REWARD_ZONE_V17`) |
| Decided value | **300000 bytes** (unchanged from v5..v16), owner decision 25 Nov 2026 |
| Alternative | 625000 bytes (Monero's agreed FCMP++ value) |
| Replaced | 10000000 (beta stressnet value, "STRESSNET SPECIFIC") |
| Guard | `hardforks.cpp` refuses to compile a mainnet activation unless `VEYLORAH_FULL_REWARD_ZONE_V17_OWNER_APPROVED` is 1 (set to 1 on 25 Nov 2026) |
| Regression test | `tests/unit_tests/veylorah_v17_params.cpp` (built into `unit_tests_fcmp`) |

## What Monero intends

ArticMine's scaling definitions `MoneroScaling2026-02.pdf` (consensus agreed at the 17 Dec 2025 MRL meeting; wallet fees Jan 2026; cited in `src/cryptonote_core/blockchain.h`) define the FCMP++ fork as:

- ZM (minimum penalty-free zone) raised from 300000 to **625000** bytes.
- Long-term median ML: growth and decline per step reduced from 1.7x to **1.2x**, over 100000 blocks.
- Penalty median MN = min(max(MS, ML), **8**·ML), down from 50·ML. MS is the 100-block median.
- A block is valid if 0 < MB ≤ 2·MN. Penalty P = R·B², where B = MB/MN − 1.
- Reference tx weight TR = 10000 bytes, outside consensus. The beta code uses `DYNAMIC_FEE_REFERENCE_TRANSACTION_WEIGHT_V17 = 12500`, and this note does not change it.
- Wallet fee levels are f_L = R·TR/MFW² and 4×, 16×, 64× that, plus f_X = 2R/MFW.
- Pre-fork block weights are rescaled by ZM/ZM_old only if ML_old > ZM_old.

The beta tree implements all of this (`blockchain.cpp`: 5/6–6/5 clamp, `SURGE_FACTOR_V17 = 8`, `get_dynamic_base_fee_estimate_2026_scaling`), except ZM, which is still the stressnet 10000000. The Veylorah ML has always been at the floor (blocks are tiny), so the ZM/ZM_old transition rescaling never applies to Veylorah.

From v17 the maximum tx weight is fixed (`FCMP_PLUS_PLUS_MAX_TX_WEIGHT = 178063`) and no longer derived from the zone. A 128-input FCMP++ sweep therefore fits under either value.

## Numbers for Veylorah

Inputs:
- Base reward R ≈ 32.7 VEY at the target v17 height (about 1.3M VEY generated). Monero's tail is 0.6 XMR; Veylorah's R is about 55 times larger in coin units.
- 120 s blocks, so 720 blocks/day.
- Measured FCMP++ weights (FCMP-REPORT §5): 1-in/2-out 7650, 2-in 9093, 16-in 27887.
- Measured verify time on this 2 vCPU workspace: about 46 ms per 2-in tx (an upper bound).
- Fee formula as in the code, with TR = 12500.

| ZM (bytes) | 2-in txs per block (penalty-free) | low / normal fee for a 2-in tx | cost to fill the zone at f_L | zone-full bloat | max block (2·8·ZM) | verify full zone / max block |
|---|---|---|---|---|---|---|
| **300000** (decided) | 32 (≈ 23,000/day) | 0.041 / 0.165 VEY | 1.36 VEY/block, 981 VEY/day | 216 MB/day, 79 GB/yr | 4.8 MB | ~1.5 s / ~24 s |
| 625000 (Monero) | 68 (≈ 49,000/day) | 0.0095 / 0.038 VEY | 0.65 VEY/block, 471 VEY/day | 450 MB/day, 164 GB/yr | 10 MB | ~3.2 s / ~51 s |
| 10000000 (stressnet) | 1,099 | 0.00004 / 0.0001 VEY | 0.04 VEY/block | 7.2 GB/day | 160 MB | — |

For comparison, today's v16 minimum fee is about 0.0023 VEY for a ~2.2 kB CLSAG tx.

## Rationale for 300000

1. **FCMP++ tx sizes.** FCMP++ txs are 3–5× larger than CLSAG txs. At 300000 the zone still holds 32 typical 2-in txs per block, or 10 sixteen-input sweeps. That is several orders of magnitude above Veylorah's current volume. The largest valid tx (178063) fits with room left.
2. **Blocks at 120 s.** Zone capacity is about 23,000 txs/day before any penalty. ML can then grow 1.2× per long-term step, and MS up to 8·ML within about 50 blocks, so real demand still scales the chain. 300000 only sets the floor.
3. **Spam and bloat on a small chain.** A miner who stuffs its own blocks pays the fees back to itself. Within the zone that bloat is therefore free to anyone with hash power, and on a chain with few miners such a party may control a large share of blocks.
   - 300000 halves that free-bloat ceiling: 79 GB/yr instead of 164 GB/yr at a 100% share.
   - It also doubles the cost of fee-paying spam per filled block.
   - It halves the worst-case block a node must verify within 120 s: 4.8 MB instead of 10 MB, about 24 s instead of 51 s on a small 2-vCPU VPS.
4. **Penalty and median dynamics.** With ML pinned at ZM, MN = min(max(MS, ZM), 8·ZM). Blocks may reach 2·MN, and a block above MN loses R·B².
   - Because R is about 33 VEY, the penalty for leaving the zone is large in coin terms, so sustained growth needs real fee demand.
   - A lower ZM also keeps the 8× short-term burst within what small nodes can handle.
   - The fee floor f_L ∝ R·TR/ZM² gives a strong spam deterrent while R is large. It falls as the median grows.
5. **No change from today.** 300000 is the live chain's current zone, so v17 changes no capacity parameter for users and operators.

## Costs of 300000, and reasons to prefer 625000 instead

- **Higher fees per tx.**
  - About 4.3× the 625000 level: 0.041 vs 0.0095 VEY for a low-priority 2-in tx.
  - About 18× today's CLSAG fee. This comes from larger txs and the larger TR, not from the zone alone.
- **Divergence from upstream.** It differs from Monero's agreed parameter, so third-party tools calibrated for 625000 (fee estimators, pool payout batching) need Veylorah's value.
- **Later change cost.** Raising the floor later needs another hard fork. The median-driven scaling grows capacity automatically, but not the floor.

## Decision steps (done 25 Nov 2026)

1. Value chosen by the owner: **300000**.
2. `VEYLORAH_FULL_REWARD_ZONE_V17 = 300000`, `VEYLORAH_FULL_REWARD_ZONE_V17_OWNER_APPROVED = 1`.
3. `PINNED_ZONE_V17 = 300000` in `tests/unit_tests/veylorah_v17_params.cpp`; the test now also pins the approval flag at 1.
4. `unit_tests_fcmp` rebuilt and rerun (FCMP-REPORT.md §11).
5. The public-testnet package is rebuilt from the final commit, so the testnet runs this value before mainnet does.

Sources: [MoneroScaling2026-02.pdf](https://github.com/ArticMine/Monero-Documents/blob/master/MoneroScaling2026-02.pdf); [MoneroScaling2025-07.pdf](https://github.com/ArticMine/Monero-Documents/blob/master/MoneroScaling2025-07.pdf); [seraphis-migration launch TODO #53](https://github.com/seraphis-migration/monero/issues/53).

Internal engineering note (Oliver Bennett, core protocol). This is not an independent review.
