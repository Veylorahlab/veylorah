# Decision note: mainnet v17 / v18 activation heights

**Status: TARGET SET 25 Nov 2026 (revised 17:20 UTC); heights NOT yet set in the code.**

Owner target (revised 25 Nov 2026 17:20 UTC, replacing the earlier 6 Jan 2027 target): **v17 ≈ 18300 (~Thu 10 Dec 2026 ~14:00 UTC), v18 = v17 + 720 (≈ 19020, ~Fri 11 Dec 2026 ~14:00 UTC)**. One week of public testnet, then mainnet. The heights are re-estimated from the live mainnet tip at testnet sign-off (~Mon 7 Dec 2026) and only then written to `src/veylorah_upgrade_heights.h` with `mainnet_activation_set = true`. Until then mainnet stays guarded: v17/v18 cannot activate. `FULL_REWARD_ZONE_V17` is decided (300000, `DECISION-FULL-REWARD-ZONE-V17.md`), so the only remaining gate is these heights.

The only values still to set (at sign-off) are in `src/veylorah_upgrade_heights.h`:

```
constexpr bool     mainnet_activation_set = false;   // -> true
constexpr uint64_t MAINNET_V17_HEIGHT     = 0;       // -> ~18300 (re-estimate at sign-off)
constexpr uint64_t MAINNET_V18_HEIGHT     = 0;       // -> MAINNET_V17_HEIGHT + 720
constexpr int64_t  MAINNET_V17_TIME       = 0;       // -> ~1796911200 (Thu 10 Dec 2026 14:00 UTC)
constexpr int64_t  MAINNET_V18_TIME       = 0;       // -> ~1796997600 (Fri 11 Dec 2026 14:00 UTC)
```

While `mainnet_activation_set` is false, the fork table uses unreachable placeholder heights (400000000 / 400000720), so a mainnet build keeps the live v16 rules at every height. Compile-time checks enforce:
- v17 > 10000 + 720 (after the miner-privacy fork);
- 0 < v18 − v17 ≤ 10080;
- the times are set;
- `VEYLORAH_FULL_REWARD_ZONE_V17_OWNER_APPROVED == 1` (set on 25 Nov 2026).

There is no runtime override.

## Basis

- Mainnet height about **7,600 on Wed 25 Nov 2026 17:20 UTC** (owner). Target 120 s, so 720 blocks/day. All heights below are estimated from that anchor.
- Block 10000 (miner-privacy fork) about **Sun 29 Nov 2026 ~01:20 UTC**.
- Public FCMP++ testnet deploy **Mon 30 Nov 2026**; one week of testnet; sign-off about **Mon 7 Dec 2026**.
- Notice: about 3 days from sign-off to v17. This replaces the earlier "at least 14 days" rule. The owner accepts the short notice because mainnet has only two independent miners, who can be contacted directly.

## Target schedule (owner, revised 25 Nov 2026 17:20 UTC)

| Milestone | Date (UTC) | Mainnet height (approx.) |
|---|---|---|
| Miner-privacy fork | Sun 29 Nov 2026 ~01:20 | 10000 |
| Public testnet deploy (FCMP++ build from the final candidate commit) | Mon 30 Nov 2026 | ~11,040 |
| Testnet run (1 week): external nodes, FCMP++ transfers incl. two-payment transfers, pool and explorer on the testnet, wallet restore/rescan, a reorg drill | 30 Nov – 7 Dec | |
| **Testnet sign-off**; signed release and upgrade manifest published (heights fixed in the release) | **Mon 7 Dec 2026** | ~16,080 |
| Notice period (~3 days; both independent miners contacted directly) | 7 Dec – 10 Dec | |
| **v17 (FCMP++/Carrot)** | **Thu 10 Dec 2026 ~14:00** | **≈ 18300** |
| **v18 (FCMP++ only)** | **Fri 11 Dec 2026 ~14:00** | **≈ 19020** (v17 + 720, 1 day) |

- **Gap v17 → v18 = 720 blocks (1 day).** During v17, legacy ring txs and FCMP++ txs are both valid, so in-flight 0.18-wallet txs can confirm, and the 60-block coinbase lock clears more than ten times over. The testnet uses a 20-block gap, so 720 is conservative while still short.
- **Compile-time checks:** 18300 > 10000 + 720, and 0 < 720 ≤ 10080. Both hold.
- **Date accuracy.** These dates are estimates. Difficulty retargets within about a day, so only the average deviation of the real block time from 120 s matters. A 2% average deviation over the ~10,700 blocks from 25 Nov to v17 moves v17 by about ±0.3 days. Re-estimate from the real chain at sign-off. If the projected date moves by more than half a day, shift the heights before publishing the release, never after.
- **If sign-off slips,** keep at least 3 days between the published release and v17, by moving both heights by the same amount (720 blocks per day of slip).
- **Risk of the short notice.** A node or miner that has not upgraded by v17 rejects the first v17 block and stays on the old chain. Upgrade both independent miners, the pool, the seed nodes and the explorer before v17, and check each one's version. The earlier target of 6 Jan 2027 is withdrawn.

## Owner steps

1. At testnet sign-off (~Mon 7 Dec), re-estimate v17 from the live tip so that it still lands ~Thu 10 Dec 2026 ~14:00 UTC, set v18 = v17 + 720, and set the five values above. (`VEYLORAH_FULL_REWARD_ZONE_V17_OWNER_APPROVED` is already 1.)
2. Publish the signed upgrade manifest with the same heights in the same commit.
3. Build and confirm that `veylorah_release_check --production …` prints the new heights without "PLACEHOLDER".
4. Run `contrib/veylorah/mainnet-replay/replay-mainnet.sh` on that release build.

Internal engineering note (Oliver Bennett, core protocol). This is not an independent review.
