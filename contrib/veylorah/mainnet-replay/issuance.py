#!/usr/bin/env python3
"""Independent issuance model from genesis vs a node's get_coinbase_tx_sum and block headers.

usage: issuance.py NODE_RPC [END_HEIGHT_EXCLUSIVE]   (RPC = PORT or HOST:PORT; default host 127.0.0.1)

Read-only. Model (cryptonote_basic_impl.cpp get_block_reward + cryptonote_tx_utils.cpp construct_miner_tx):
  target = 60 s if major < 2 else 120 s; shift = 20 - (target/60 - 1); tail = 0.3 VEY * target/60
  base   = max((2^64-1 - generated) >> shift, tail)      (blocks at or below the penalty-free zone; checked)
  paid   = base + fee; if 2 <= major < 4: paid -= paid % 10^8  (BASE_REWARD_CLAMP_THRESHOLD)
  emission(block) = paid - fee; generated += emission
Veylorah mainnet genesis pays 0 (zero premine); testnet genesis pays the normal base reward.
The funding allocation is part of the coinbase, so header.reward = base + fees.
Fees come from the block's own transactions: rct txnFee, or inputs - outputs for version-1 txs.
Prints "ISSUANCE MODEL MATCHES FROM GENESIS" (exit 0) or "ISSUANCE MODEL MISMATCH" (exit 1)."""
import json, sys, urllib.request

def call(port, path, payload, timeout=600):
    host, _, p = str(port).rpartition(":")
    req = urllib.request.Request(f"http://{host or '127.0.0.1'}:{p}/{path}", json.dumps(payload).encode(),
                                 {"Content-Type": "application/json"})
    return json.load(urllib.request.urlopen(req, timeout=timeout))

def rpc(port, method, params=None):
    r = call(port, "json_rpc", {"jsonrpc": "2.0", "id": "0", "method": method, "params": params or {}})
    if "error" in r or "result" not in r:
        raise RuntimeError(f"RPC {method} on {port}: {r.get('error')}")
    return r["result"]

def tx_fee(j):
    rs = j.get("rct_signatures") or {}
    if rs.get("type", 0) != 0:
        return rs["txnFee"]
    ins = sum(v["key"]["amount"] for v in j.get("vin", []) if "key" in v)
    outs = sum(o["amount"] for o in j.get("vout", []))
    return ins - outs

def main():
    if len(sys.argv) < 2:
        print(__doc__); sys.exit(2)
    port = sys.argv[1]
    info = rpc(port, "get_info")
    end = int(sys.argv[2]) if len(sys.argv) > 2 else info["height"]
    nettype = info.get("nettype", "")
    M = (1 << 64) - 1
    gen = fees_total = bad = clamped = above_zone = 0
    for lo in range(0, end, 1000):
        hi = min(end, lo + 1000) - 1
        for x in rpc(port, "get_block_headers_range", {"start_height": lo, "end_height": hi})["headers"]:
            h, v = x["height"], x["major_version"]
            tm = 1 if v < 2 else 2
            base = max((M - gen) >> (20 - (tm - 1)), 300000000000 * tm)
            fee = 0
            if x["num_txes"]:
                b = rpc(port, "get_block", {"height": h})
                r = call(port, "get_transactions", {"txs_hashes": b["tx_hashes"], "decode_as_json": True})
                if r.get("status") != "OK" or len(r.get("txs", [])) != len(b["tx_hashes"]):
                    raise RuntimeError(f"get_transactions failed at height {h}: {r.get('status')}")
                fee = sum(tx_fee(json.loads(t["as_json"])) for t in r["txs"])
            paid = base + fee
            if h == 0 and nettype == "mainnet":
                paid = 0  # Veylorah mainnet genesis: 0 atomic units, 0 outputs (launch manifest)
            elif 2 <= v < 4:
                paid -= paid % 100000000; clamped += 1
            zone = 20000 if v < 2 else (60000 if v < 5 else 300000)
            if x["block_weight"] > max(x.get("long_term_weight", 0), zone):
                above_zone += 1
                print("WARNING block above the penalty-free zone; penalty not modelled:", h)
            if x["reward"] != paid:
                bad += 1
                if bad <= 10: print("MISMATCH", h, "header.reward", x["reward"], "model", paid, "fee", fee)
            gen += paid - fee; fees_total += fee
    s = rpc(port, "get_coinbase_tx_sum", {"height": 0, "count": end})
    tip = rpc(port, "get_block_header_by_height", {"height": end - 1})["block_header"]["hash"]
    ok = bad == 0 and s["emission_amount"] == gen and s["fee_amount"] == fees_total
    print(f"range [0,{end}) terminal block {end-1} {tip} ({nettype})")
    print(f"model: emission {gen} fees {fees_total} (v2-v3 clamped blocks {clamped}, above-zone blocks {above_zone}); "
          f"per-block header.reward mismatches {bad}")
    print(f"daemon get_coinbase_tx_sum(0,{end}): emission {s['emission_amount']} fees {s['fee_amount']}")
    print("ISSUANCE MODEL MATCHES FROM GENESIS" if ok else "ISSUANCE MODEL MISMATCH")
    sys.exit(0 if ok else 1)

if __name__ == "__main__":
    try:
        main()
    except Exception as e:
        print(f"ERROR: {e}"); print("ISSUANCE MODEL MISMATCH"); sys.exit(1)
