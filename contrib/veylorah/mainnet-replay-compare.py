#!/usr/bin/env python3
"""Compare a live Veylorah node with a replay node running the FCMP++ build.

usage: mainnet-replay-compare.py LIVE_RPC REPLAY_RPC [STEP]
  e.g. mainnet-replay-compare.py http://127.0.0.1:58081 http://127.0.0.1:58181
Compares every block hash (or every STEP-th, plus the last), the
get_coinbase_tx_sum totals and the hard-fork state up to the common height.
Read-only: only GET-style RPC calls are made."""
import json, sys, urllib.request
def jr(url, m, p=None):
    req = urllib.request.Request(url + "/json_rpc", data=json.dumps({"jsonrpc": "2.0", "id": "0", "method": m, "params": p or {}}).encode(),
                                 headers={"Content-Type": "application/json"})
    r = json.loads(urllib.request.urlopen(req, timeout=300).read())
    if "error" in r: raise RuntimeError(r["error"])
    return r["result"]
live, rep = sys.argv[1], sys.argv[2]
step = int(sys.argv[3]) if len(sys.argv) > 3 else 1
H = min(jr(live, "get_info")["height"], jr(rep, "get_info")["height"])
bad = 0
heights = list(range(0, H, step)) + ([H - 1] if (H - 1) % step else [])
for h in heights:
    a = jr(live, "get_block_header_by_height", {"height": h})["block_header"]
    b = jr(rep, "get_block_header_by_height", {"height": h})["block_header"]
    if (a["hash"], a["reward"], a["major_version"]) != (b["hash"], b["reward"], b["major_version"]):
        bad += 1; print("MISMATCH at height %d: live %s replay %s" % (h, a["hash"], b["hash"]))
        if bad > 10: break
ca = jr(live, "get_coinbase_tx_sum", {"height": 0, "count": H})
cb = jr(rep, "get_coinbase_tx_sum", {"height": 0, "count": H})
print("common height %d, compared %d blocks, mismatches %d" % (H, len(heights), bad))
print("live   get_coinbase_tx_sum(0,%d): emission %s fee %s" % (H, ca["emission_amount"], ca["fee_amount"]))
print("replay get_coinbase_tx_sum(0,%d): emission %s fee %s" % (H, cb["emission_amount"], cb["fee_amount"]))
ok = bad == 0 and (ca["emission_amount"], ca["fee_amount"]) == (cb["emission_amount"], cb["fee_amount"])
print("RESULT:", "PASS" if ok else "FAIL")
sys.exit(0 if ok else 1)
