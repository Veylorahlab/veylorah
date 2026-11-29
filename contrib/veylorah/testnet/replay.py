"""Replay blocks (and their txs) from one local node to another via RPC.
usage: replay.py SRC_PORT DST_PORT FROM TO"""
import sys, json, urllib.request
def post(port, path, payload):
    req = urllib.request.Request("http://127.0.0.1:%d/%s" % (port, path), data=json.dumps(payload).encode(), headers={"Content-Type": "application/json"})
    return json.loads(urllib.request.urlopen(req, timeout=600).read().decode())
def jr(port, m, p): return post(port, "json_rpc", {"jsonrpc": "2.0", "id": "0", "method": m, "params": p})
src, dst, a, b = map(int, sys.argv[1:5])
ok = 0
for h in range(a, b + 1):
    blk = jr(src, "get_block", {"height": h})["result"]
    j = json.loads(blk["json"])
    if j.get("tx_hashes"):
        txs = post(src, "get_transactions", {"txs_hashes": j["tx_hashes"]})["txs"]
        for t in txs:
            r = post(dst, "send_raw_transaction", {"tx_as_hex": t["as_hex"], "do_not_relay": True})
            if r.get("status") != "OK":
                print("h=%d tx %s rejected: %s" % (h, t["tx_hash"], r)); 
    r = jr(dst, "submit_block", [blk["blob"]])
    if "error" in r:
        print("h=%d block REJECTED by destination: %s" % (h, r["error"])); break
    ok += 1
src_hash = jr(src, "get_block_header_by_height", {"height": h})["result"]["block_header"]["hash"]
print("replayed %d blocks (%d..%d)" % (ok, a, a + ok - 1))
n = a + ok
mism = 0
for i in range(n):
    x = jr(src, "get_block_header_by_height", {"height": i})["result"]["block_header"]["hash"]
    y = jr(dst, "get_block_header_by_height", {"height": i})["result"]["block_header"]["hash"]
    mism += x != y
print("block hashes 0..%d identical on both nodes: %s (mismatches %d)" % (n - 1, mism == 0, mism))
cs = [jr(p, "get_coinbase_tx_sum", {"height": 0, "count": n})["result"] for p in (src, dst)]
print("get_coinbase_tx_sum(0,%d) src emission=%d fee=%d | dst emission=%d fee=%d | equal=%s" % (
    n, cs[0]["emission_amount"], cs[0]["fee_amount"], cs[1]["emission_amount"], cs[1]["fee_amount"],
    (cs[0]["emission_amount"], cs[0]["fee_amount"]) == (cs[1]["emission_amount"], cs[1]["fee_amount"])))
