"""Veylorah FCMP++ private testnet scenario. Usage: run.py <phase>"""
import sys, json, os, time, hashlib
sys.path.insert(0, os.path.dirname(__file__))
from vt import *

STATE = "/build/vtest2/state.json"
def load():
    return json.load(open(STATE)) if os.path.exists(STATE) else {}
def save(s):
    json.dump(s, open(STATE, "w"), indent=1)

FUNDS = []  # filled by setup

def addr_of(name):
    open_wallet(name)
    return wrpc("get_address")["address"]

def wallet_snapshot(name, tag):
    open_wallet(name)
    wrpc("refresh", {})
    bal = wrpc("get_balance", {"all_accounts": True})
    inc = wrpc("incoming_transfers", {"transfer_type": "all"}).get("transfers", [])
    rows = sorted((t["tx_hash"], t.get("global_index", -1), t["amount"], t.get("block_height", -1), t["spent"]) for t in inc)
    log("wallets.txt", "[%s] %s height=%d balance=%d unlocked=%d outputs=%d spent=%d" % (
        tag, name, height(), bal["balance"], bal["unlocked_balance"], len(rows), sum(1 for r in rows if r[4])))
    return {"balance": bal["balance"], "unlocked": bal["unlocked_balance"], "outputs": rows}

def phase_setup():
    s = load()
    for n in ["A", "B", "C"]:
        wrpc("create_wallet", {"filename": n, "password": "", "language": "English"})
        s.setdefault("addr", {})[n] = wrpc("get_address")["address"]
        wrpc("close_wallet")
    rc, out = tool("devaddr")
    log("setup.txt", out)
    for line in out.strip().splitlines():
        name, address, _, sk, _, vk = line.split()
        spend = int(sk, 16).to_bytes(32, "little").hex()
        view = int(vk, 16).to_bytes(32, "little").hex()
        wrpc("generate_from_keys", {"filename": name, "address": address, "spendkey": spend, "viewkey": view,
                                    "password": "", "restore_height": 0})
        s["addr"][name] = address
        wrpc("close_wallet")
    save(s)
    log("setup.txt", json.dumps(s["addr"], indent=1))

def transfer(src, dst_addr, amount):
    open_wallet(src)
    wrpc("refresh", {})
    r = wrpc("transfer", {"destinations": [{"address": dst_addr, "amount": amount}], "get_tx_hex": False})
    log("transfers.txt", "h=%d %s -> %s amount=%d tx=%s fee=%d" % (height(), src, dst_addr[:12], amount, r["tx_hash"], r["fee"]))
    return r["tx_hash"]

def legacy_negative():
    s = load()
    t = rpc("get_block_template", {"wallet_address": s["addr"]["A"], "reserve_size": 8})
    rc, out = tool("inspect", "testnet", t["blocktemplate_blob"])
    log("negative.txt", "=== pre-fork template h=%d (expect legacy 5-output layout)\n%s" % (t["height"], out))
    rc, bad = tool("tamper", "legacy-amount", "testnet", t["blocktemplate_blob"], s["addr"]["A"])
    r = rpc_try("submit_block", [bad.strip()])
    log("negative.txt", "legacy-amount (fund0 -1, miner +1): submit_block -> %s" % json.dumps(r.get("error", r.get("result"))))
    s["neg_legacy"] = "error" in r
    for mode in ["priv-oldlayout", "priv-dreuse", "priv-slot", "priv-identity", "priv-fourkeys"]:
        t = rpc("get_block_template", {"wallet_address": s["addr"]["A"], "reserve_size": 8})
        rc, bad = tool("tamper", mode, "testnet", t["blocktemplate_blob"], s["addr"]["A"])
        h0 = height()
        r = rpc_try("submit_block", [bad.strip()]) if rc == 0 else {"error": "tool: " + bad}
        log("negative.txt", "%s (h=%d, miner-privacy range): submit_block -> %s ; height %d -> %d" % (mode, t["height"], json.dumps(r.get("error", r.get("result"))), h0, height()))
    # control: the honest template is accepted
    t = rpc("get_block_template", {"wallet_address": s["addr"]["A"], "reserve_size": 8})
    r = rpc_try("submit_block", [t["blocktemplate_blob"]])
    log("negative.txt", "control (honest template h=%d): submit_block -> %s" % (t["height"], json.dumps(r.get("error", r.get("result")))))
    save(s)

PRIV = "http://127.0.0.1:48181"   # privacy-patch (v0.18-based) QA node, H=100

def crosscheck(tag):
    """Replay my chain into the privacy-patch node, then compare both nodes' templates."""
    import subprocess
    hp = rpc("get_info", url=PRIV)["height"]; h = height()
    if h > hp:
        out = subprocess.run(["python3", os.path.join(os.path.dirname(__file__), "replay.py"), "48081", "48181", str(hp), str(h - 1)],
                             capture_output=True, text=True).stdout
        log("crosscheck.txt", "[%s] replay FCMP-branch blocks %d..%d into privacy-patch node:\n%s" % (tag, hp, h - 1, out.strip()))
    s = load(); A = s["addr"]["A"]
    tm = rpc("get_block_template", {"wallet_address": A, "reserve_size": 8})
    tp = rpc("get_block_template", {"wallet_address": A, "reserve_size": 8}, url=PRIV)
    rc, out = tool("samelayout", tm["blocktemplate_blob"], tp["blocktemplate_blob"])
    log("crosscheck.txt", "[%s] template height %d: FCMP-branch reserved_offset=%d, privacy-patch reserved_offset=%d, blob len %d / %d\n%s" % (
        tag, tm["height"], tm["reserved_offset"], tp["reserved_offset"], len(tm["blocktemplate_blob"]) // 2, len(tp["blocktemplate_blob"]) // 2, out.strip()))
    # the privacy-patch node's template must also validate on the FCMP-branch node and vice versa: inspect both
    for name, t in (("FCMP-branch", tm), ("privacy-patch", tp)):
        rc, out = tool("inspect", "testnet", t["blocktemplate_blob"])
        log("crosscheck.txt", "  %s template recomputed by FCMP-branch rules: %s" % (name, out.strip().splitlines()[-1]))

def phase_prefork():
    s = load(); A = s["addr"]["A"]; B = s["addr"]["B"]; C = s["addr"]["C"]
    log("chain.txt", "start height %d hard_fork_info %s" % (height(), json.dumps(rpc("hard_fork_info"))))
    mine_to(90, A)
    log("chain.txt", "height %d" % height())
    crosscheck("pre-H")
    transfer("A", B, 150 * 10**12); transfer("A", C, 120 * 10**12); transfer("A", B, 40 * 10**12)
    mine_to(height() + 12, A)
    transfer("B", C, 30 * 10**12); transfer("C", A, 20 * 10**12); transfer("B", A, 10 * 10**12)
    mine_to(height() + 12, A)
    transfer("C", B, 15 * 10**12)
    mine_to(200, A)
    legacy_negative()
    transfer("A", C, 25 * 10**12); transfer("B", C, 5 * 10**12)
    mine_to(height() + 12, A)
    transfer("C", B, 7 * 10**12)
    mine_to(290, A)
    crosscheck("H..v17")
    h = height()
    snap = {}
    for n in ["A", "B", "C", "fund0", "fund1", "fund2", "fund3"]:
        snap[n] = wallet_snapshot(n, "pre-fork")
    s["prefork_snapshot"] = snap
    s["prefork_height"] = h
    s["prefork_sum"] = rpc("get_coinbase_tx_sum", {"height": 0, "count": h})
    hashes = [rpc("get_block_header_by_height", {"height": i})["block_header"]["hash"] for i in range(h)]
    s["prefork_hashes"] = hashes
    save(s)
    log("chain.txt", "pre-fork height %d coinbase_tx_sum(0,%d) = %s" % (h, h, json.dumps(s["prefork_sum"])))
    log("chain.txt", "pre-fork block-hash list sha256 = %s" % hashlib.sha256("\n".join(hashes).encode()).hexdigest())


def block_blob(h):
    return rpc("get_block", {"height": h})["blob"]

def phase_fork():
    s = load(); A = s["addr"]["A"]
    mine_to(299, A)
    hf = rpc("hard_fork_info")
    log("chain.txt", "h=%d hard_fork_info version=%s earliest_height=%s" % (height(), hf["version"], hf.get("earliest_height")))
    mine_to(305, A)
    log("chain.txt", "h=%d hard_fork_info %s" % (height(), json.dumps(rpc("hard_fork_info"))))
    for hh in [298, 299, 300, 301]:
        hdr = rpc("get_block_header_by_height", {"height": hh})["block_header"]
        rc, out = tool("inspect", "testnet", block_blob(hh))
        log("fork_blocks.txt", "=== block %d major_version=%d reward=%d hash=%s\n%s" % (hh, hdr["major_version"], hdr["reward"], hdr["hash"], out))
    mine_to(335, A)
    log("chain.txt", "h=%d hard_fork_info %s" % (height(), json.dumps(rpc("hard_fork_info"))))
    for hh in [319, 320, 321]:
        hdr = rpc("get_block_header_by_height", {"height": hh})["block_header"]
        rc, out = tool("inspect", "testnet", block_blob(hh))
        log("fork_blocks.txt", "=== block %d major_version=%d reward=%d hash=%s\n%s" % (hh, hdr["major_version"], hdr["reward"], hdr["hash"], out))

def phase_rpc_template():
    s = load(); A = s["addr"]["A"]
    for rs in [0, 8, 60]:
        t = rpc("get_block_template", {"wallet_address": A, "reserve_size": rs})
        blob = bytearray.fromhex(t["blocktemplate_blob"])
        off = t["reserved_offset"]
        info = "reserve_size=%d height=%d reserved_offset=%d miner_output_index=%d blob_len=%d" % (
            rs, t["height"], off, t["miner_output_index"], len(blob))
        if rs:
            # A pool writes its own bytes into the reserved area; the blob must stay a valid block.
            blob[off:off + rs] = bytes(range(1, rs + 1))
            rc, out = tool("inspect", "testnet", blob.hex())
            info += "\n-- after writing %d pool bytes at reserved_offset: inspect rc=%d\n%s" % (rs, rc, out)
            # submit the pool-modified template (fixed difficulty 1: any nonce is valid PoW)
            r = rpc_try("submit_block", [blob.hex()])
            info += "submit_block(pool-modified template) -> %s ; height now %d" % (json.dumps(r.get("error", r.get("result"))), height())
        log("rpc_template.txt", info)

def phase_negative():
    s = load(); A = s["addr"]["A"]
    results = {}
    for mode in ["amount", "destination", "anchor", "ephemeral", "extra-output", "none"]:
        t = rpc("get_block_template", {"wallet_address": A, "reserve_size": 8})
        rc, bad = tool("tamper", mode, "testnet", t["blocktemplate_blob"], A)
        if rc != 0:
            log("negative.txt", "%s: tool failed: %s" % (mode, bad)); continue
        rc2, out = tool("inspect", "testnet", bad.strip())
        h0 = height()
        r = rpc_try("submit_block", [bad.strip()])
        res = r.get("error", r.get("result"))
        results[mode] = "error" in r
        log("negative.txt", "=== post-fork mode=%s template_height=%d height_before=%d height_after=%d submit_block -> %s\n-- tampered coinbase as seen by independent recomputation (inspect rc=%d):\n%s" % (
            mode, t["height"], h0, height(), json.dumps(res), rc2, out))
    s["neg_postfork"] = results
    save(s)

def phase_link():
    s = load(); A = s["addr"]["A"]
    for hh in [50, 99, 100, 101, 250, 299, 300, 330]:
        rc, out = tool("link", "testnet", block_blob(hh), A)
        log("linkability.txt", "block %d (miner address A tested): rc=%d %s" % (hh, rc, out.strip()))

WALLETS = ["A", "B", "C", "fund0", "fund1", "fund2", "fund3"]

def phase_rescan():
    s = load(); A = s["addr"]["A"]
    mine_to(int(os.environ.get("RESCAN_HEIGHT", "380")), A)
    snap = {}
    for n in WALLETS:
        open_wallet(n)
        wrpc("rescan_blockchain", {"hard": True})
        snap[n] = wallet_snapshot(n, "post-fork-rescan")
    s["postfork_snapshot"] = snap
    save(s)
    # every pre-fork output must be found again
    for n in WALLETS:
        pre = {(r[0], r[1], r[2]) for r in s["prefork_snapshot"][n]["outputs"]}
        post = {(r[0], r[1], r[2]) for r in snap[n]["outputs"]}
        pre_h = {(r[0], r[1]): r[3] for r in s["prefork_snapshot"][n]["outputs"]}
        missing = pre - post
        log("rescan.txt", "%s: pre-fork outputs=%d found after rescan=%d missing=%d (post-fork total outputs=%d)" % (
            n, len(pre), len(pre & post), len(missing), len(post)))

def phase_spend():
    s = load()
    dest = {"A": "B", "B": "C", "C": "A", "fund0": "A", "fund1": "A", "fund2": "B", "fund3": "C"}
    s.setdefault("sweeps", {})
    for n in [w for w in WALLETS if w not in s["sweeps"]]:
        open_wallet(n)
        wrpc("refresh", {})
        bal = wrpc("get_balance")
        t0 = time.time()
        try:
            r = wrpc("sweep_all", {"address": s["addr"][dest[n]], "get_tx_hex": True}, timeout=7200)
            txs = r.get("tx_hash_list", [])
            log("spend.txt", "%s: balance=%d unlocked=%d -> sweep_all to %s: %d txs, amounts=%s fees=%s (%.1fs)" % (
                n, bal["balance"], bal["unlocked_balance"], dest[n], len(txs), r.get("amount_list"), r.get("fee_list"), time.time() - t0))
            s["sweeps"][n] = txs
            # record tx types
            for h_ in txs[:3]:
                tx = other("get_transactions", {"txs_hashes": [h_], "decode_as_json": True})["txs"][0]
                j = json.loads(tx["as_json"])
                log("spend.txt", "   tx %s version=%d rct_type=%s inputs=%d outputs=%d in_pool=%s" % (
                    h_, j["version"], j.get("rct_signatures", {}).get("type"), len(j["vin"]), len(j["vout"]), tx.get("in_pool")))
        except Exception as e:
            log("spend.txt", "%s: sweep_all FAILED: %s" % (n, e))
        save(s)
        # mine a couple of blocks so pool does not grow without bound
        mine_to(height() + 2, s["addr"]["A"])

def phase_confirm():
    s = load()
    mine_to(height() + 12, s["addr"]["A"])
    for n, txs in s.get("sweeps", {}).items():
        conf = 0
        for i in range(0, len(txs), 50):
            r = other("get_transactions", {"txs_hashes": txs[i:i+50]})
            conf += sum(1 for t in r.get("txs", []) if not t.get("in_pool") and t.get("block_height", 0) > 0)
        log("spend.txt", "%s: %d/%d sweep txs confirmed in blocks" % (n, conf, len(txs)))
    pool = other("get_transaction_pool")
    log("spend.txt", "tx pool size after confirmation blocks: %d" % len(pool.get("transactions", []) or []))
    for n in WALLETS:
        snap = wallet_snapshot(n, "after-spend")
        pre = {(r[0], r[1], r[2]) for r in s["prefork_snapshot"][n]["outputs"]}
        spent = {(r[0], r[1], r[2]) for r in snap["outputs"] if r[4]}
        log("spend.txt", "%s: pre-fork outputs=%d now spent=%d unspent=%d" % (n, len(pre), len(pre & spent), len(pre - spent)))

def expected_version(h, v17=300, v18=320):
    if h >= v18: return 18
    if h >= v17: return 17
    return max(1, min(h, 16))

def split(subsidy, h):
    if not (16 <= h < 16 + 6*365*24*60//2):
        return subsidy, [0, 0, 0, 0]
    pool = subsidy // 5
    w = [572, 165, 119, 144]
    f = [(pool // 1000) * w[i] + ((pool % 1000) * w[i]) // 1000 for i in range(3)]
    f.append(pool - sum(f))
    return subsidy - pool, f

def phase_privrange():
    """Miner rewards from [H, v17) found after rescan and spent after v18."""
    import collections
    open_wallet("A")
    inc = wrpc("incoming_transfers", {"transfer_type": "all"})["transfers"]
    for lo, hi, label in ((16, 99, "funded, before H (public miner key)"), (100, 299, "[H, v17) miner-privacy layout"), (300, 346, "v17+ Carrot (unlocked before sweep)")):
        rows = [t for t in inc if lo <= t["block_height"] <= hi and t["amount"] > 20 * 10**12]
        log("privrange.txt", "A: coinbase miner outputs from heights %d-%d (%s): %d found, %d spent" % (lo, hi, label, len(rows), sum(t["spent"] for t in rows)))
    s = load()
    pre = [r for r in s["prefork_snapshot"]["A"]["outputs"] if 100 <= r[3] <= 289]
    post = {(r[0], r[1], r[2]) for r in s["postfork_snapshot"]["A"]["outputs"]}
    log("privrange.txt", "A: [H,290) outputs in pre-fork snapshot %d, found again after post-fork hard rescan %d" % (len(pre), sum(1 for r in pre if (r[0], r[1], r[2]) in post)))
    for n_ in ["fund0", "fund1", "fund2", "fund3"]:
        open_wallet(n_)
        inc = wrpc("incoming_transfers", {"transfer_type": "all"})["transfers"]
        rows = [t for t in inc if 100 <= t["block_height"] <= 299]
        log("privrange.txt", "%s: funding outputs from heights 100-299: %d found, %d spent" % (n_, len(rows), sum(t["spent"] for t in rows)))

def phase_emission():
    """Independent emission model vs daemon (get_coinbase_tx_sum, per-block headers)."""
    s = load()
    H = height()
    M = (1 << 64) - 1
    gen = 0
    mism = 0
    rows = []
    fee_total = 0
    for h in range(H):
        hdr = rpc("get_block_header_by_height", {"height": h})["block_header"]
        v = hdr["major_version"]
        if v != expected_version(h):
            mism += 1; log("emission.txt", "VERSION MISMATCH h=%d got %d expected %d" % (h, v, expected_version(h)))
        blk = rpc("get_block", {"height": h})
        j = json.loads(blk["json"])
        cb_total = sum(o["amount"] for o in j["miner_tx"]["vout"])
        fees = 0
        if j.get("tx_hashes"):
            txs = other("get_transactions", {"txs_hashes": j["tx_hashes"], "decode_as_json": True})["txs"]
            for t in txs:
                tj = json.loads(t["as_json"])
                fees += tj.get("rct_signatures", {}).get("txnFee", 0)
        fee_total += fees
        if h == 0:
            expected = cb_total  # testnet genesis amount fixed in GENESIS_TX
            assert expected == 17592186044415, expected
        else:
            target_min = 1 if v < 2 else 2
            esf = 20 - (target_min - 1)
            base = (M - gen) >> esf
            base = max(base, 300000000000 * target_min)
            expected = base - (base % 100000000) if v in (2, 3) else base
        emitted = cb_total - fees
        if emitted != expected:
            mism += 1; log("emission.txt", "EMISSION MISMATCH h=%d emitted=%d expected=%d" % (h, emitted, expected))
        gen += expected
        if h in (0, 1, 2, 3, 4, 15, 16, 17, 298, 299, 300, 301, 319, 320, 321) or h == H - 1:
            m, f = split(expected, h)
            rows.append("h=%d v=%d subsidy=%d fees=%d coinbase_total=%d expected_split=miner %d funds %s cumulative=%d" % (h, v, expected, fees, cb_total, m, f, gen))
    cs = rpc("get_coinbase_tx_sum", {"height": 0, "count": H})
    for r in rows: log("emission.txt", r)
    log("emission.txt", "MODEL: blocks 0..%d expected total emission=%d, total fees=%d, mismatches=%d" % (H - 1, gen, fee_total, mism))
    log("emission.txt", "DAEMON get_coinbase_tx_sum(0,%d) = %s" % (H, json.dumps(cs)))
    log("emission.txt", "emission_amount == model: %s ; fee_amount == fees seen: %s" % (cs["emission_amount"] == gen, cs["fee_amount"] == fee_total))
    pre_h = s["prefork_height"]
    cs_pre = rpc("get_coinbase_tx_sum", {"height": 0, "count": pre_h})
    log("emission.txt", "pre-fork range (0,%d): recorded before fork %s ; now %s ; identical=%s" % (
        pre_h, json.dumps(s["prefork_sum"]), json.dumps(cs_pre), cs_pre == s["prefork_sum"]))
    hashes = [rpc("get_block_header_by_height", {"height": i})["block_header"]["hash"] for i in range(pre_h)]
    log("emission.txt", "pre-fork block hashes unchanged after fork, wallets, sweeps: %s" % (hashes == s["prefork_hashes"]))

def phase_audit_funding():
    """Recompute every funded coinbase independently (inspect tool) for all blocks."""
    H = height(); bad = 0; n_leg = 0; n_car = 0
    for h in range(16, H):
        blob = rpc("get_block", {"height": h})["blob"]
        blk = json.loads(rpc("get_block", {"height": h})["json"])
        fees = 0
        if blk.get("tx_hashes"):
            for t in other("get_transactions", {"txs_hashes": blk["tx_hashes"], "decode_as_json": True})["txs"]:
                fees += json.loads(t["as_json"]).get("rct_signatures", {}).get("txnFee", 0)
        rc, out = tool("inspect", "testnet", blob, str(fees))
        ok = rc == 0 and out.count("fund") >= 4
        if h >= 300: n_car += ok
        else: n_leg += ok
        if not ok:
            bad += 1; log("funding_audit.txt", "FAIL h=%d\n%s" % (h, out))
    log("funding_audit.txt", "funded blocks 16..%d: legacy-valid=%d carrot-valid=%d failures=%d" % (H - 1, n_leg, n_car, bad))

if __name__ == "__main__":
    globals()["phase_" + sys.argv[1]]()
