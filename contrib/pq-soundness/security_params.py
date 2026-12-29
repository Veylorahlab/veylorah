#!/usr/bin/env python3
# Copyright (c) 2026, The Veylorah Project
#
# Recomputes the soundness level of the post-quantum payment proof (profiles A8 and A9) from
# the parameters the code configures, independently of the proof library's calculator, and
# compares with that calculator's figures.
#
#   contrib/pq-soundness/security_params.py PARAMS.json [--json OUT.json]
#
# PARAMS.json is written by the kit test params::kit_security_params (security-params.json
# in the results directory): FRI blowup, queries, grinding, folding, field size, constraint
# count and degree, quotient chunks, batched functions, and the library's own figures.
#
# THIS IS ANALYSIS UNDER STATED ASSUMPTIONS, NOT A PROOF. The regimes:
#
#   conjectured   the "capacity" conjecture as used by ethSTARK and most deployments: each
#                 query catches a cheat with probability 1 - rho. Known to be false in general
#                 (ePrint 2025/2010, 2025/2046); kept because it is the figure usually quoted.
#   johnson       proven list-decoding regime up to the Johnson bound, using the proximity-gap
#                 theorem of Ben-Sasson, Carmon, Ishai, Kopparty, Saraf (BCIKS20, ePrint
#                 2020/654, Thm 1.5 / 8.3 constants as summarised by Habock, ePrint 2022/1216),
#                 with the batching and folding errors charged at that theorem's constant and
#                 the DEEP-ALI errors charged with the Johnson list size; m optimised.
#   unique        proven unique-decoding regime: each query catches with probability
#                 (1 - rho) / 2.
#   quantum       a generic estimate for an attacker with a quantum computer: every
#                 Fiat-Shamir soundness term halves (Grover search over retries, which also
#                 halves the value of grinding), Merkle collisions by the BHT algorithm at
#                 2/3 of the digest's classical 128. Not a QROM proof (see
#                 docs/pq-crypto-analysis.md, section 3.4).
#
# Every regime is capped by the collision resistance of the Merkle commitments (256-bit
# Keccak digests: 128 bits classically).
import argparse
import json
import math
import sys


def log2(x):
    return math.log2(x)


def regimes(p):
    rho = 2.0 ** -p["log_blowup"]
    s = p["num_queries"]
    g = p["query_pow_bits"] + p.get("commit_pow_bits", 0) * 0
    ext_bits = p["extension_degree"] * log2(p["base_modulus"])  # |E| = p^3
    n = 2 ** p["degree_bits"]  # committed trace length (after the zero-knowledge doubling)
    lde = n * 2 ** p["log_blowup"]
    C = p["num_constraints"]
    D = p["max_constraint_degree"]
    combo = p["max_combo"]
    arity = 2 ** p["max_log_arity"]
    rounds = math.ceil((p["degree_bits"] - p["log_final_poly_len"]) / p["max_log_arity"])
    hash_cap = p["collision_resistance"]
    out = {}
    for k_name in ("num_batched_layout", "num_batched_conservative"):
        k = p[k_name]
        r = {}
        # conjectured (capacity): queries at log(1/rho) each
        q = s * log2(1 / rho) + g
        deep = ext_bits - log2(D * n + combo * n)
        ali = ext_bits - log2(C)
        batch = ext_bits - log2(k * lde)
        r["conjectured"] = {"query": q, "deep": deep, "ali": ali, "batch": batch,
                            "total": min(q, deep, ali, batch, hash_cap)}
        # unique decoding
        qu = s * -log2((1 + rho) / 2) + g
        r["unique"] = {"query": qu, "total": min(qu, hash_cap)}
        # Johnson / list decoding with BCIKS20 constants, m optimised
        best = None
        for m in range(3, 129):
            alpha = math.sqrt(rho) * (1 + 1 / (2 * m))
            qj = s * -log2(alpha) + g
            gap = ((m + 0.5) ** 7) / (3 * rho ** 1.5) * lde ** 2  # numerator of the BCIKS20 error
            bj = ext_bits - log2((k - 1) * gap)
            fj = ext_bits - log2(rounds * (arity - 1) * gap)
            L = (m + 0.5) / math.sqrt(rho)
            dj = ext_bits - log2(L * (D * n + combo * n))
            aj = ext_bits - log2(L * C)
            tot = min(qj, bj, fj, dj, aj, hash_cap)
            if best is None or tot > best["total"]:
                best = {"m": m, "query": qj, "batch": bj, "fold": fj, "deep": dj, "ali": aj, "total": tot}
        r["johnson"] = best
        # quantum (generic halving)
        r["quantum_johnson"] = {"total": min(best["total"] / 2, hash_cap * 2 / 3)}
        r["quantum_conjectured"] = {"total": min(r["conjectured"]["total"] / 2, hash_cap * 2 / 3)}
        out[k_name] = r
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("params")
    ap.add_argument("--json")
    a = ap.parse_args()
    params = json.load(open(a.params))
    report = {}
    bad = 0
    print("Soundness bits, recomputed (analysis under the stated assumptions, not a proof)")
    print(f"{'':4} {'batched':>8} {'conject.':>9} {'Johnson':>8} {'unique':>7} {'quantum(J)':>11}   library: conj / LDR / UDR")
    for name, p in params.items():
        r = regimes(p)
        report[name] = r
        for kn, label in (("num_batched_layout", p["num_batched_layout"]), ("num_batched_conservative", p["num_batched_conservative"])):
            x = r[kn]
            lib = p["calculator_layout" if kn == "num_batched_layout" else "calculator_conservative"]
            print(f"{name:4} {label:>8} {x['conjectured']['total']:9.2f} {x['johnson']['total']:8.2f} {x['unique']['total']:7.2f} "
                  f"{x['quantum_johnson']['total']:11.2f}   {lib['conjectured']} / {lib['proven_list_decoding']} / {lib['proven_unique_decoding']}")
            # The independent figures must agree with the library's to within 2 bits
            # (different paper versions use slightly different constants).
            for mine, theirs in ((x["johnson"]["total"], lib["proven_list_decoding"]),
                                 (x["unique"]["total"], lib["proven_unique_decoding"]),
                                 (x["conjectured"]["total"], lib["conjectured"])):
                if abs(mine - theirs) > 2.0:
                    print(f"   DISAGREES with the library by more than 2 bits: {mine:.2f} vs {theirs}")
                    bad += 1
        j = r["num_batched_layout"]["johnson"]
        print(f"     {name} Johnson terms (m={j['m']}): query {j['query']:.2f}, batching {j['batch']:.2f}, "
              f"folding {j['fold']:.2f}, DEEP {j['deep']:.2f}, ALI {j['ali']:.2f}")
    if a.json:
        json.dump(report, open(a.json, "w"), indent=1)
    a8 = report["A8"]["num_batched_layout"]
    a9 = report["A9"]["num_batched_layout"]
    print("Assumptions: Fiat-Shamir in the random-oracle model with Keccak; the batched-FRI and DEEP-ALI")
    print("analyses apply to the shared commitment of joint.rs (the reviewer's point, see the kit's doc);")
    print("grinding bits count fully classically and half against a quantum attacker.")
    print(f"KIT-COUNT a8_conjectured {a8['conjectured']['total']:.2f}")
    print(f"KIT-COUNT a8_johnson {a8['johnson']['total']:.2f}")
    print(f"KIT-COUNT a8_unique {a8['unique']['total']:.2f}")
    print(f"KIT-COUNT a8_quantum {a8['quantum_johnson']['total']:.2f}")
    print(f"KIT-COUNT a9_johnson {a9['johnson']['total']:.2f}")
    print(f"KIT-RESULT A8: {a8['conjectured']['total']:.0f} conjectured (hash cap), {a8['johnson']['total']:.1f} proven (Johnson, BCIKS20), "
          f"{a8['unique']['total']:.1f} unique-decoding, about {a8['quantum_johnson']['total']:.0f} against a quantum attacker; "
          f"A9: {a9['johnson']['total']:.1f} proven, about {a9['quantum_johnson']['total']:.0f} quantum; {bad} disagreements with the library")
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
