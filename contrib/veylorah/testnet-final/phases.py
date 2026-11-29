import sys, os, json, time, subprocess, hashlib
sys.path.insert(0, os.path.dirname(__file__))
from suite import *
ST = T + "/state.json"
def load(): return json.load(open(ST)) if os.path.exists(ST) else {}
def save(s): json.dump(s, open(ST, "w"), indent=1)

def p_build_chain():
    """Node 1 offline: wallets, mining with restarts before/at/after H, v17, v18; transfers before each fork."""
    s = load()
    start_node(1)
    log("chain.txt", "genesis %s ; hard_fork_info %s" % (jr(N[1][1], "get_block_header_by_height", {"height": 0})["block_header"]["hash"], json.dumps(jr(N[1][1], "hard_fork_info"))))
    wp = start_wallet()
    for n in ["W1", "W2", "P1", "P2", "P8", "P16"]:
        w("create_wallet", {"filename": n, "password": "", "language": "English"}); s.setdefault("addr", {})[n] = w("get_address")["address"]; w("close_wallet")
    save(s); A = s["addr"]["W1"]
    for target in [40, 59, 60, 61, 100, 119, 120, 121, 139, 140, 141]:
        mine_to(1, target, A)
        top = info(1)["top_block_hash"]; stop_node(1); start_node(1); top2 = info(1)["top_block_hash"]
        hf = jr(N[1][1], "hard_fork_info")["version"]
        nxt = mine_to(1, target + 1, A)
        log("restart.txt", "restart at height %d (hf %d): top before %s after %s same=%s ; next block accepted -> height %d" % (target, hf, top[:16], top2[:16], top == top2, nxt))
        if target == 100:
            openw("W1")
            r = w("transfer", {"destinations": [{"address": s["addr"]["W2"], "amount": 5 * 10**12}]})
            log("txs.txt", "pre-v17 transfer W1->W2 5: tx %s fee %d inputs %d" % (r["tx_hash"], r["fee"], len(json.loads(other(N[1][1], "get_transactions", {"txs_hashes": [r["tx_hash"]], "decode_as_json": True})["txs"][0]["as_json"])["vin"])))
    stop_wallet(wp)

def p_resume_restarts():
    """Continue the restart series after the harness fix (pid-file race)."""
    s = load(); A = s["addr"]["W1"]
    start_node(1)
    for target in [139, 140, 141]:
        mine_to(1, target, A)
        top = info(1)["top_block_hash"]; stop_node(1); start_node(1); top2 = info(1)["top_block_hash"]
        hf = jr(N[1][1], "hard_fork_info")["version"]
        nxt = mine_to(1, target + 1, A)
        log("restart.txt", "restart at height %d (hf %d): top before %s after %s same=%s ; next block accepted -> height %d" % (target, hf, top[:16], top2[:16], top == top2, nxt))

def p_perf_and_txs():
    """After v18: 1-in/2-out transfer; 1/2/8/16-input sweeps with timing and peak memory."""
    s = load(); A = s["addr"]["W1"]
    mine_to(1, 230, A)
    wp = start_wallet(); openw("W1")
    # fund P-wallets with exactly N outputs each (max 8 destinations per tx)
    for name, n in (("P1", 1), ("P2", 2), ("P8", 8), ("P16", 16)):
        left = n
        while left:
            k = min(8, left)
            r = w("transfer", {"destinations": [{"address": s["addr"][name], "amount": 10**12}] * k})
            log("txs.txt", "fund %s with %d outputs: tx %s" % (name, k, r["tx_hash"])); left -= k
            mine_to(1, height(1) + 1, A); w("refresh")
    mine_to(1, height(1) + 11, A)
    # 1-in/2-out FCMP++ transfer from W2 (which holds one 5-coin output)
    openw("W2")
    t0 = time.time(); r = w("transfer", {"destinations": [{"address": s["addr"]["W1"], "amount": 10**12}], "get_tx_hex": True}); dt = time.time() - t0
    j = json.loads(other(N[1][1], "get_transactions", {"txs_hashes": [r["tx_hash"]], "decode_as_json": True})["txs"][0]["as_json"])
    log("txs.txt", "1-in/2-out FCMP++ transfer W2->W1: tx %s inputs %d outputs %d rct_type %s weight %d fee %d build+prove %.1fs" % (r["tx_hash"], len(j["vin"]), len(j["vout"]), j["rct_signatures"]["type"], r["weight"], r["fee"], dt))
    stop_wallet(wp)
    # perf: fresh wallet-rpc process per measurement so VmHWM is per-transaction
    for name in ("P1", "P2", "P8", "P16"):
        wp = start_wallet(); openw(name)
        t0 = time.time(); r = w("sweep_all", {"address": s["addr"]["W1"], "get_tx_hex": True, "do_not_relay": True}); dt = time.time() - t0
        hwm = [l for l in open("/proc/%d/status" % wp.pid).read().splitlines() if l.startswith("VmHWM")][0]
        t1 = time.time(); rr = other(N[1][1], "send_raw_transaction", {"tx_as_hex": r["tx_blob_list"][0]}); vt = time.time() - t1
        tx = r["tx_hash_list"][0]
        j = json.loads(other(N[1][1], "get_transactions", {"txs_hashes": [tx], "decode_as_json": True})["txs"][0]["as_json"])
        log("perf.txt", "%s: %d inputs %d outputs, tx blob %d bytes, weight %d; wallet sweep (select+prove+sign) %.2fs; wallet-rpc %s; daemon send_raw_transaction (full verification incl. FCMP++) %.3fs status %s" % (
            name, len(j["vin"]), len(j["vout"]), len(r["tx_blob_list"][0]) // 2, r["weight_list"][0], dt, hwm, vt, rr.get("status")))
        stop_wallet(wp)
    mine_to(1, height(1) + 2, A)

def p_negative_tx():
    s = load(); A = s["addr"]["W1"]
    wp = start_wallet(); openw("W1")
    base = w("transfer", {"destinations": [{"address": s["addr"]["W2"], "amount": 10**12}], "do_not_relay": True, "get_tx_hex": True})
    hexx = base["tx_blob"]
    for mode in ["proof-flip", "fee", "outpk", "keyimage"]:
        rc, bad, err = tool("txmutate", mode, hexx)
        r = other(N[1][1], "send_raw_transaction", {"tx_as_hex": bad, "do_not_relay": True})
        log("negative_tx.txt", "%s: %s -> send_raw_transaction status=%s reason=%r flags=%s" % (mode, err, r.get("status"), r.get("reason"),
            {k: v for k, v in r.items() if isinstance(v, bool) and v}))
    # malformed: truncated blob
    r = other(N[1][1], "send_raw_transaction", {"tx_as_hex": hexx[:-64], "do_not_relay": True})
    log("negative_tx.txt", "truncated blob (-32 bytes): status=%s reason=%r" % (r.get("status"), r.get("reason")))
    # duplicate spend: two different txs from the same inputs
    mine_to(1, height(1) + 11, A)
    w("close_wallet"); openw("W2")
    t1 = w("sweep_all", {"address": s["addr"]["W1"], "do_not_relay": True, "get_tx_hex": True})
    t2 = w("sweep_all", {"address": s["addr"]["P1"], "do_not_relay": True, "get_tx_hex": True})
    r1 = other(N[1][1], "send_raw_transaction", {"tx_as_hex": t1["tx_blob_list"][0]})
    r2 = other(N[1][1], "send_raw_transaction", {"tx_as_hex": t2["tx_blob_list"][0]})
    log("negative_tx.txt", "double spend in mempool: tx1 %s -> %s ; tx2 %s (same key images) -> status=%s double_spend=%s" % (
        t1["tx_hash_list"][0][:16], r1.get("status"), t2["tx_hash_list"][0][:16], r2.get("status"), r2.get("double_spend")))
    mine_to(1, height(1) + 1, A)
    r3 = other(N[1][1], "send_raw_transaction", {"tx_as_hex": t2["tx_blob_list"][0]})
    r4 = other(N[1][1], "send_raw_transaction", {"tx_as_hex": t1["tx_blob_list"][0]})
    log("negative_tx.txt", "after tx1 mined: tx2 resubmitted -> status=%s double_spend=%s ; tx1 resubmitted -> status=%s reason=%r" % (
        r3.get("status"), r3.get("double_spend"), r4.get("status"), r4.get("reason")))
    stop_wallet(wp)

def p_p2p_reorg():
    s = load(); A = s["addr"]["W1"]
    mine_to(1, 260, A)
    top1 = info(1)["top_block_hash"]; H1 = height(1)
    # node 3: replay 1..99 from node 1 (offline), then mine its own branch across v17 and v18
    start_node(3)
    out = subprocess.run(["python3", "/build/vtest2/scripts/replay.py", str(N[1][1]), str(N[3][1]), "1", "99"], capture_output=True, text=True).stdout
    log("reorg.txt", "node3 replay 1..99 from node1:\n" + out.strip())
    mine_to(3, 180, s["addr"]["W2"])
    alt = info(3)["top_block_hash"]
    log("reorg.txt", "node3 own branch from 100 to %d (crosses v17=120 and v18=140), top %s ; node1 height %d top %s" % (height(3), alt[:16], H1, top1[:16]))
    # P2P: node 1 and node 3 online on loopback only; node 2 fresh from genesis
    stop_node(1); stop_node(3)
    start_node(1, offline=False, peers=(2, 3)); start_node(3, offline=False, peers=(1,)); t0 = time.time()
    start_node(2, offline=False, peers=(1,))
    while True:
        a, b, c = info(1), info(2), info(3)
        if b["height"] == a["height"] and c["top_block_hash"] == a["top_block_hash"] and b["top_block_hash"] == a["top_block_hash"]: break
        if time.time() - t0 > 3600: break
        time.sleep(2)
    dt = time.time() - t0
    log("p2p.txt", "node2 (fresh, genesis) synced to height %d in %.1fs; node3 reorganised from its own branch to node1 chain: top %s == %s : %s" % (
        b["height"], dt, c["top_block_hash"][:16], a["top_block_hash"][:16], c["top_block_hash"] == a["top_block_hash"]))
    log("p2p.txt", "non-loopback TCP connections on testnet ports during sync: %s" % (remote_conns() or "none"))
    mism = sum(1 for h in range(height(1)) if jr(N[1][1], "get_block_header_by_height", {"height": h})["block_header"]["hash"] != jr(N[2][1], "get_block_header_by_height", {"height": h})["block_header"]["hash"])
    cs = [jr(N[k][1], "get_coinbase_tx_sum", {"height": 0, "count": height(1)})["emission_amount"] for k in (1, 2, 3)]
    log("p2p.txt", "block hash mismatches node1 vs node2 over 0..%d: %d ; emission node1/2/3 %s equal=%s" % (height(1) - 1, mism, cs, len(set(cs)) == 1))
    for k in (1, 3):
        g = subprocess.run(["grep", "-c", "-i", "REORGANIZE\\|reorganiz", "%s/node%d/veylorahd.log" % (T, k)], capture_output=True, text=True).stdout.strip()
        log("reorg.txt", "node%d log lines mentioning reorganize: %s" % (k, g))
    alt_now = jtry(N[3][1], "get_block_header_by_hash", {"hash": alt})
    log("reorg.txt", "node3 former tip %s now: %s" % (alt[:16], "orphan/alt (not on main chain)" if "error" in alt_now or alt_now["result"]["block_header"].get("orphan_status") else "MAIN CHAIN?!"))

if __name__ == "__main__":
    for ph in sys.argv[1:]:
        globals()["p_" + ph]()
