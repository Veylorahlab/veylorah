#!/usr/bin/env python3
"""Compare a REFERENCE node (live binary) and a CANDIDATE node (this build) block by block.

usage: replay_compare.py REF_RPC CAND_RPC [END_HEIGHT_EXCLUSIVE]   (RPC = PORT or HOST:PORT; default host 127.0.0.1)

Read-only: only get_info, get_block_headers_range, get_coinbase_tx_sum and get_block_header_by_height.
Prints IDENTICAL (exit 0) only if, for EVERY height in [0, END):
  hash, prev_hash, miner_tx_hash, reward, major_version, minor_version, timestamp, nonce are equal,
and get_coinbase_tx_sum(0, END) emission and fee are equal on both nodes, and the per-1000-block
coinbase sums are equal. Anything else (mismatch, RPC error, short chain) prints DIFFERENT or ERROR
and exits non-zero. END defaults to the lower of the two chain heights (the common tip)."""
import json, sys, urllib.request

def rpc(port, method, params=None, timeout=600):
    host, _, p = str(port).rpartition(":")
    req = urllib.request.Request(f"http://{host or '127.0.0.1'}:{p}/json_rpc",
        json.dumps({"jsonrpc": "2.0", "id": "0", "method": method, "params": params or {}}).encode(),
        {"Content-Type": "application/json"})
    r = json.load(urllib.request.urlopen(req, timeout=timeout))
    if "error" in r or "result" not in r:
        raise RuntimeError(f"RPC {method} on {port}: {r.get('error')}")
    res = r["result"]
    if res.get("status") not in (None, "OK"):
        raise RuntimeError(f"RPC {method} on {port}: status {res.get('status')}")
    return res

def main():
    if len(sys.argv) < 3:
        print(__doc__); sys.exit(2)
    ref, cand = sys.argv[1], sys.argv[2]
    hr, hc = rpc(ref, "get_info")["height"], rpc(cand, "get_info")["height"]
    end = int(sys.argv[3]) if len(sys.argv) > 3 else min(hr, hc)
    if end < 1 or end > min(hr, hc):
        print(f"ERROR: END {end} outside both chains (reference height {hr}, candidate height {hc})"); sys.exit(1)
    keys = ("hash", "prev_hash", "miner_tx_hash", "reward", "major_version", "minor_version", "timestamp", "nonce")
    checked = 0
    for lo in range(0, end, 1000):
        hi = min(end, lo + 1000)
        a = rpc(ref, "get_block_headers_range", {"start_height": lo, "end_height": hi - 1})["headers"]
        b = rpc(cand, "get_block_headers_range", {"start_height": lo, "end_height": hi - 1})["headers"]
        if len(a) != hi - lo or len(b) != hi - lo:
            print(f"ERROR: short header range at [{lo},{hi})"); sys.exit(1)
        for x, y in zip(a, b):
            for k in keys:
                if x[k] != y[k]:
                    print(f"DIFFERENT at height {x['height']}: {k} reference={x[k]} candidate={y[k]}"); sys.exit(1)
            checked += 1
        sa = rpc(ref, "get_coinbase_tx_sum", {"height": lo, "count": hi - lo})
        sb = rpc(cand, "get_coinbase_tx_sum", {"height": lo, "count": hi - lo})
        if (sa["emission_amount"], sa["fee_amount"]) != (sb["emission_amount"], sb["fee_amount"]):
            print(f"DIFFERENT coinbase sum in [{lo},{hi}): reference={sa} candidate={sb}"); sys.exit(1)
    sa = rpc(ref, "get_coinbase_tx_sum", {"height": 0, "count": end})
    sb = rpc(cand, "get_coinbase_tx_sum", {"height": 0, "count": end})
    if (sa["emission_amount"], sa["fee_amount"]) != (sb["emission_amount"], sb["fee_amount"]):
        print(f"DIFFERENT total coinbase sum: reference={sa} candidate={sb}"); sys.exit(1)
    term = rpc(cand, "get_block_header_by_height", {"height": end - 1})["block_header"]["hash"]
    print(f"range [0,{end}) = {checked} blocks; terminal block {end-1} {term}")
    print(f"coinbase_tx_sum emission {sa['emission_amount']} fee {sa['fee_amount']} (both nodes)")
    print("IDENTICAL")

if __name__ == "__main__":
    try:
        main()
    except Exception as e:
        print(f"ERROR: {e}"); sys.exit(1)
