#!/usr/bin/env python3
"""Veylorah FCMP++ multisig end-to-end test on a private, offline testnet (127.0.0.1 only).

Phases (resumable; state in $ROOT/state.json):
  setup    start daemon + wallet-rpc pool, miner wallet, mine to unlock
  kex      create multisig wallets BEFORE v17: M3 (2-of-3: A,B,C), M2 (2-of-2: D,E),
           escrows E1/E2/E3 (2-of-3: buyer, seller, arbitrator), legacy sync round
  fund     pre-fork funding: CLSAG transfers + coinbase straight to M3 / M2
  fork     mine across v17 and v18 ($V17/$V18, default 300/320), post-fork Carrot deposits, unlock
  spend    post-fork FROST spends from M3 for every ordered signer pair, M2 both orders,
           negative checks, escrow cycles (payout to buyer, payout to seller, dispute),
           pre-fork wallet sweep, single-signer transfer
Usage: msig_e2e.py <phase|all>
"""
import json, os, subprocess, sys, time, urllib.request, itertools

ROOT = os.environ.get("MSIG_ROOT", "/build/msig-test")
BIN = os.environ.get("BIN", "/build/veylorah-msig/build/release/bin")
DPORT, P2P = 48281, 48280
WPORTS = {"m": 48290, "p1": 48291, "p2": 48292, "p3": 48293, "p4": 48294, "p5": 48295}
DAEMON = "http://127.0.0.1:%d" % DPORT
os.environ.setdefault("VEYLORAH_FCMP_MSIG_JOURNAL_DIR", os.path.join(ROOT, "journal-user"))
EVID = os.path.join(ROOT, "evidence")
os.makedirs(EVID, exist_ok=True)
STATE = os.path.join(ROOT, "state.json")
# fork heights of the build under test: 300/320 on the original multisig branch; the merged
# privacy-merge tree's release testnet forks at 2100/2120 (miner privacy at 2000)
V17, V18 = int(os.environ.get("V17", "300")), int(os.environ.get("V18", "320"))
ATOMIC = 10**12

def load_state():
    return json.load(open(STATE)) if os.path.exists(STATE) else {}
def save_state(s):
    json.dump(s, open(STATE, "w"), indent=1)
S = load_state()

def log(text):
    with open(os.path.join(EVID, "e2e.log"), "a") as f:
        f.write(text + "\n")
    print(text, flush=True)

def _post(url, payload, timeout=1800):
    req = urllib.request.Request(url, data=json.dumps(payload).encode(), headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return json.loads(r.read().decode())

def jrpc(url, method, params=None, timeout=1800):
    r = _post(url + "/json_rpc", {"jsonrpc": "2.0", "id": "0", "method": method, "params": params or {}}, timeout)
    if "error" in r:
        raise RuntimeError("%s: %s" % (method, r["error"].get("message", r["error"])))
    return r["result"]

def d(method, params=None):
    return jrpc(DAEMON, method, params)
def dother(path, params=None):
    return _post(DAEMON + "/" + path, params or {})
def height():
    return d("get_info")["height"]

# ---------------------------------------------------------------- processes
def up(url):
    try:
        _post(url + "/json_rpc", {"jsonrpc": "2.0", "id": "0", "method": "get_version"}, 5)
        return True
    except Exception:
        return False

def start_daemon():
    if up(DAEMON):
        return
    dd = os.path.join(ROOT, "node")
    os.makedirs(dd, exist_ok=True)
    subprocess.Popen([BIN + "/veylorahd", "--testnet", "--offline", "--non-interactive", "--data-dir", dd,
        "--log-file", dd + "/veylorahd.log", "--log-level", "1", "--p2p-bind-ip", "127.0.0.1",
        "--p2p-bind-port", str(P2P), "--no-igd", "--rpc-bind-ip", "127.0.0.1", "--rpc-bind-port", str(DPORT),
        "--no-zmq", "--disable-dns-checkpoints", "--fixed-difficulty", "1"],
        stdout=open(dd + "/stdout", "a"), stderr=subprocess.STDOUT)
    for _ in range(120):
        if up(DAEMON):
            return
        time.sleep(1)
    raise RuntimeError("daemon did not start")

CUR = {}
def start_wallets():
    wd = os.path.join(ROOT, "wallets")
    os.makedirs(wd, exist_ok=True)
    for name, port in WPORTS.items():
        url = "http://127.0.0.1:%d" % port
        if up(url):
            continue
        subprocess.Popen([BIN + "/veylorah-wallet-rpc", "--testnet", "--daemon-address", "127.0.0.1:%d" % DPORT,
            "--trusted-daemon", "--rpc-bind-ip", "127.0.0.1", "--rpc-bind-port", str(port), "--disable-rpc-login",
            "--wallet-dir", wd, "--log-file", "%s/rpc-%s.log" % (wd, name), "--log-level", "1", "--non-interactive"],
            stdout=open("%s/rpc-%s.out" % (wd, name), "a"), stderr=subprocess.STDOUT)
        for _ in range(60):
            if up(url):
                break
            time.sleep(1)

# wallet -> process pool. each role uses its own process so participants never share one.
PROC = {"miner": "m"}
for i, w in enumerate(["A", "D", "E1b", "E2b", "E3b", "single"]): PROC[w] = "p1"
for w in ["B", "E", "E1s", "E2s", "E3s"]: PROC[w] = "p2"
for w in ["C", "E1a", "E2a", "E3a"]: PROC[w] = "p3"

def w(name, method, params=None, timeout=3600):
    p = PROC[name]
    url = "http://127.0.0.1:%d" % WPORTS[p]
    if CUR.get(p) != name:
        try:
            jrpc(url, "close_wallet")
        except Exception:
            pass
        jrpc(url, "open_wallet", {"filename": name, "password": ""})
        CUR[p] = name
    return jrpc(url, method, params, timeout)

def w_try(name, method, params=None):
    try:
        return True, w(name, method, params)
    except Exception as e:
        return False, str(e)

def create(name):
    p = PROC[name]
    url = "http://127.0.0.1:%d" % WPORTS[p]
    try:
        jrpc(url, "close_wallet")
    except Exception:
        pass
    if os.path.exists(os.path.join(ROOT, "wallets", name + ".keys")):
        jrpc(url, "open_wallet", {"filename": name, "password": ""})
    else:
        jrpc(url, "create_wallet", {"filename": name, "password": "", "language": "English"})
    CUR[p] = name
    return w(name, "get_address")["address"]

# ---------------------------------------------------------------- mining
def submit_template_block(address):
    t = d("get_block_template", {"wallet_address": address, "reserve_size": 8})
    r = _post(DAEMON + "/json_rpc", {"jsonrpc": "2.0", "id": "0", "method": "submit_block", "params": [t["blocktemplate_blob"]]})
    if "error" in r:
        raise RuntimeError("submit_block: %r" % r["error"])

def mine(n, address=None):
    address = address or S["addr"]["miner"]
    target = height() + n
    if n > 30 and os.environ.get("BUILTIN_MINER"):
        r = dother("start_mining", {"miner_address": address, "threads_count": 1, "do_background_mining": False, "ignore_battery": True})
        try:
            while height() < target - 5:
                time.sleep(0.3)
        finally:
            dother("stop_mining")
        time.sleep(1)
    while height() < target:
        submit_template_block(address)
    return height()

def mine_to(h, address=None):
    if height() < h:
        mine(h - height(), address)
    return height()

def refresh(name):
    return w(name, "refresh")

def bal(name):
    refresh(name)
    b = w(name, "get_balance")
    return b["balance"], b["unlocked_balance"]

# ---------------------------------------------------------------- multisig helpers
def make_msig(names, threshold):
    infos = {}
    for n in names:
        create(n)
        infos[n] = w(n, "prepare_multisig", {"enable_multisig_experimental": True})["multisig_info"]
    cur = {}
    for n in names:
        r = w(n, "make_multisig", {"multisig_info": [infos[o] for o in names], "threshold": threshold, "password": ""})
        cur[n] = r["multisig_info"]
    for rnd in range(len(names) + 1):
        ready = all(w(n, "is_multisig")["ready"] for n in names)
        if ready:
            break
        nxt = {}
        for n in names:
            r = w(n, "exchange_multisig_keys", {"multisig_info": [cur[o] for o in names if o != n], "password": ""})
            nxt[n] = r["multisig_info"]
            addr = r["address"]
        cur = nxt
    addrs = {w(n, "get_address")["address"] for n in names}
    assert len(addrs) == 1, "multisig addresses differ"
    for n in names:
        st = w(n, "is_multisig")
        assert st["multisig"] and st["ready"] and st["threshold"] == threshold, st
    return addrs.pop()

def sync(names):
    """Haveno-style export/import round across all participants."""
    for n in names:
        refresh(n)  # Haveno refreshes before exporting
    infos = {n: w(n, "export_multisig_info")["info"] for n in names}
    for n in names:
        w(n, "import_multisig_info", {"info": [infos[o] for o in names if o != n]})

def payout(names, proposer, cosigner, dests, subtract=None, check=None):
    """New flow: (1) proposer transfer  (2) co-signer sign_multisig  (3) proposer sign_multisig (+ submit)."""
    sync(names)
    params = {"destinations": dests, "do_not_relay": True, "get_tx_hex": True}
    if subtract is not None:
        params["subtract_fee_from_outputs"] = subtract
    r1 = w(proposer, "transfer", params)
    m1 = r1["multisig_txset"]
    desc = w(cosigner, "describe_transfer", {"multisig_txset": m1})
    if check:
        check(desc)
    r2 = w(cosigner, "sign_multisig", {"tx_data_hex": m1})
    assert not r2.get("tx_hash_list"), "round 2 must not complete the tx"
    m2 = r2["tx_data_hex"]
    r3 = w(proposer, "sign_multisig", {"tx_data_hex": m2})
    assert len(r3.get("tx_hash_list", [])) >= 1, "round 3 must complete the tx"
    m3 = r3["tx_data_hex"]
    r4 = w(proposer, "submit_multisig", {"tx_data_hex": m3})
    return {"txids": r4["tx_hash_list"], "fee": r1.get("fee"), "m1": m1, "m2": m2, "m3": m3, "desc": desc}

def tx_info(txid):
    r = dother("get_transactions", {"txs_hashes": [txid], "decode_as_json": True})
    t = r["txs"][0]
    j = json.loads(t["as_json"])
    return t.get("in_pool"), t.get("block_height"), j["version"], j["rct_signatures"]["type"], len(j["vin"])

# ---------------------------------------------------------------- phases
def phase_setup():
    start_daemon(); start_wallets()
    S.setdefault("addr", {})
    S["addr"]["miner"] = create("miner")
    S["addr"]["single"] = create("single")
    mine_to(80)
    log("setup: height %d, miner %s" % (height(), S["addr"]["miner"][:12]))

def phase_kex():
    start_daemon(); start_wallets()
    assert height() < V17 - 60, "kex must happen before v17"
    S["addr"]["M3"] = make_msig(["A", "B", "C"], 2)
    S["addr"]["M2"] = make_msig(["D", "E"], 2)
    for e in ["E1", "E2", "E3"]:
        S["addr"][e] = make_msig([e + "b", e + "s", e + "a"], 2)
    for k in ["M3", "M2", "E1", "E2", "E3"]:
        log("kex: %s created at height %d: %s" % (k, height(), S["addr"][k][:16]))

def phase_fund():
    start_daemon(); start_wallets()
    h0 = height()
    assert h0 < V17 - 30
    if S.get("funded"):
        log("fund: funding transfers already done (resume)")
    for k, amt in ([] if S.get("funded") else [("M3", 30), ("M2", 12), ("E1", 4), ("E2", 4), ("E3", 4)]):
        refresh("miner")
        r = w("miner", "transfer", {"destinations": [{"address": S["addr"][k], "amount": amt * ATOMIC}]})
        log("fund pre-fork: miner -> %s %d VEY tx %s (height %d)" % (k, amt, r["tx_hash"], height()))
        mine(1)
    if not S.get("funded"):
        for k in ["M3", "M2"]:
            submit_template_block(S["addr"][k])
            log("fund pre-fork: coinbase at height %d paid to %s" % (height() - 1, k))
        w("miner", "transfer", {"destinations": [{"address": S["addr"]["single"], "amount": 5 * ATOMIC}]})
        mine(12)
        S["funded"] = True; save_state(S)
    for n in ["A", "D", "E1b", "E2b", "E3b"]:
        b, u = bal(n)
        log("pre-fork balance %s: %d (unlocked %d)" % (n, b, u))
    # leave one legacy CLSAG multisig set unsigned across the fork
    sync(["A", "B", "C"])
    ok_, r = w_try("A", "transfer", {"destinations": [{"address": S["addr"]["miner"], "amount": 1 * ATOMIC}], "do_not_relay": True})
    if ok_:
        S["legacy_txset"] = r["multisig_txset"]
        log("pre-fork CLSAG multisig txset created (len %d), left unsigned across the fork" % len(r["multisig_txset"]))
    else:
        S["legacy_txset"] = None
        log("FINDING pre-fork CLSAG multisig transfer with this (beta-based) build fails: %s" % r)

def phase_fork():
    start_daemon(); start_wallets()
    mine_to(V17 - 1)
    log("pre-v17 block version %d" % d("get_last_block_header")["block_header"]["major_version"])
    mine_to(V18 + 2)
    hf = d("hard_fork_info")
    log("crossed fork: height %d hard_fork_info version %d" % (height(), hf["version"]))
    # post-fork Carrot deposits into the pre-fork multisig wallets
    for k, amt in [("M3", 6), ("M2", 3)]:
        refresh("miner")
        r = w("miner", "transfer", {"destinations": [{"address": S["addr"][k], "amount": amt * ATOMIC}]})
        log("fund post-fork (Carrot): miner -> %s %d VEY tx %s" % (k, amt, r["tx_hash"]))
        mine(1)
    submit_template_block(S["addr"]["M3"])
    log("post-fork coinbase at height %d paid to M3" % (height() - 1))
    mine(65)
    log("fork phase done at height %d" % height())

def phase_spend():
    start_daemon(); start_wallets()
    res = {"pass": [], "fail": []}
    def ok(name, cond, detail=""):
        (res["pass"] if cond else res["fail"]).append(name)
        log(("PASS " if cond else "FAIL ") + name + (" :: " + detail if detail else ""))

    # legacy CLSAG txset after the fork is refused cleanly
    if S.get("legacy_txset"):
        ok_, err = w_try("B", "sign_multisig", {"tx_data_hex": S["legacy_txset"]})
        ok("legacy CLSAG txset refused after fork", not ok_, err[:160])

    M3 = ["A", "B", "C"]
    if bal("A")[1] < 3 * ATOMIC:
        refresh("miner")
        for _ in range(3):
            w("miner", "transfer", {"destinations": [{"address": S["addr"]["M3"], "amount": 2 * ATOMIC}]})
            mine(1)
        mine(11)
        log("M3 topped up post-fork (receive after sweep): %d" % bal("A")[0])
    topped = False
    for k, probe in [("M2", "D"), ("E1", "E1b"), ("E2", "E2b"), ("E3", "E3b")]:
        if bal(probe)[0] < ATOMIC:          # regression re-runs: refill wallets emptied by a previous run
            refresh("miner")
            w("miner", "transfer", {"destinations": [{"address": S["addr"][k], "amount": 3 * ATOMIC}]})
            mine(1); topped = True
            log("topped up %s post-fork for a regression run" % k)
    if topped:
        mine(11)
    for n in ["A", "B", "C", "D", "E", "E1b", "E1s", "E1a", "E2b", "E2s", "E2a", "E3b", "E3s", "E3a"]:
        st = w(n, "is_multisig")
        ok("multisig wallet %s ready after reopen" % n, st["multisig"] and st["ready"])
    before = bal("A")
    log("M3 balance before post-fork spends: %d unlocked %d" % before)
    for i, (p, c) in enumerate(itertools.permutations(M3, 2)):
        amt = (2 + i) * ATOMIC // 10
        try:
            r = payout(M3, p, c, [{"address": S["addr"]["miner"], "amount": amt}])
            mine(1)
            inpool, bh, ver, rct, nin = tx_info(r["txids"][0])
            ok("M3 2-of-3 spend proposer=%s cosigner=%s" % (p, c), not inpool and bh and rct == 7,
               "tx %s height %s rct_type %s inputs %d" % (r["txids"][0], bh, rct, nin))
        except Exception as e:
            ok("M3 2-of-3 spend proposer=%s cosigner=%s" % (p, c), False, str(e)[:300])
        mine(10)
    for n in M3:
        b, u = bal(n)
        log("M3 balance seen by %s: %d unlocked %d" % (n, b, u))
    ok("M3 all signers agree on balance", len({bal(n)[0] for n in M3}) == 1)

    # negative: replay round 2 / tampered set
    sync(M3)
    r1 = w("A", "transfer", {"destinations": [{"address": S["addr"]["miner"], "amount": ATOMIC // 10}], "do_not_relay": True})
    m1 = r1["multisig_txset"]
    r2 = w("B", "sign_multisig", {"tx_data_hex": m1})
    ok_, err = w_try("B", "sign_multisig", {"tx_data_hex": r2["tx_data_hex"]})
    ok("co-signer refuses to sign the same set twice", not ok_, err[:160])
    ok_, err = w_try("C", "sign_multisig", {"tx_data_hex": r2["tx_data_hex"]})
    ok("third signer refused once 2 commitments exist", not ok_, err[:160])
    bad = bytearray(bytes.fromhex(m1)); bad[-40] ^= 1
    ok_, err = w_try("C", "sign_multisig", {"tx_data_hex": bad.hex()})
    ok("tampered tx set refused", not ok_, err[:160])
    ok_, err = w_try("C", "describe_transfer", {"multisig_txset": bad.hex()})
    ok("tampered tx set refused by describe_transfer", not ok_, err[:160])
    r3 = w("A", "sign_multisig", {"tx_data_hex": r2["tx_data_hex"]})
    ok_, err = w_try("A", "sign_multisig", {"tx_data_hex": r2["tx_data_hex"]})
    ok("proposer nonce is single use (second aggregation refused)", not ok_, err[:160])
    w("A", "submit_multisig", {"tx_data_hex": r3["tx_data_hex"]}); mine(11)

    # 2-of-2
    for p, c in [("D", "E"), ("E", "D")]:
        try:
            r = payout(["D", "E"], p, c, [{"address": S["addr"]["miner"], "amount": ATOMIC // 2}])
            mine(1)
            inpool, bh, ver, rct, nin = tx_info(r["txids"][0])
            ok("M2 2-of-2 spend proposer=%s cosigner=%s" % (p, c), not inpool and bh and rct == 7, "tx %s height %s" % (r["txids"][0], bh))
        except Exception as e:
            ok("M2 2-of-2 spend proposer=%s cosigner=%s" % (p, c), False, str(e)[:300])
        mine(10)

    # escrow cycles (Haveno-style: two destinations, fee subtracted from both)
    buyer_addr, seller_addr = S["addr"]["miner"], S["addr"]["single"]
    def escrow(e, proposer, cosigner, label, split):
        names = [e + "b", e + "s", e + "a"]
        b0, _ = bal(e + "b")
        d0 = {"buyer": bal("miner")[0], "seller": bal("single")[0]}
        amt_b, amt_s = int(b0 * split), b0 - int(b0 * split)
        dests = [{"address": buyer_addr, "amount": amt_b}, {"address": seller_addr, "amount": amt_s}]
        def check(desc):
            rec = {x["address"]: x["amount"] for x in desc["desc"][0]["recipients"]}
            fee = desc["desc"][0]["fee"]
            assert sum(rec.values()) + fee == b0, (rec, fee, b0)
        try:
            r = payout(names, proposer, cosigner, dests, subtract=[0, 1], check=check)
            mine(11)
            left = [bal(n)[0] for n in names]
            fee = r["fee"]
            ok("escrow %s %s (proposer %s, co-signer %s)" % (e, label, proposer, cosigner),
               all(x == 0 for x in left), "tx %s fee %s escrow left %s" % (r["txids"][0], fee, left))
        except Exception as ex:
            ok("escrow %s %s" % (e, label), False, str(ex)[:300])
    escrow("E1", "E1s", "E1b", "payout to buyer (seller creates, buyer co-signs)", 0.9)
    escrow("E2", "E2b", "E2s", "payout to seller (buyer creates, seller co-signs)", 0.1)
    escrow("E3", "E3a", "E3b", "dispute payout (arbitrator creates, winner co-signs, 80/20 award)", 0.8)

    # pre-fork wallet sweep after the fork (M3, mixed pre-fork CLSAG/coinbase + post-fork Carrot outputs)
    sync(M3)
    try:
        r1 = w("C", "sweep_all", {"address": S["addr"]["miner"], "do_not_relay": True})
        m1 = r1["multisig_txset"]
        r2 = w("A", "sign_multisig", {"tx_data_hex": m1})
        r3 = w("C", "sign_multisig", {"tx_data_hex": r2["tx_data_hex"]})
        r4 = w("C", "submit_multisig", {"tx_data_hex": r3["tx_data_hex"]})
        mine(11)
        txs = r4["tx_hash_list"]
        left = [bal(n) for n in M3]
        ok("pre-fork 2-of-3 wallet sweep_all after v18", all(x[0] == 0 for x in left),
           "txs %s balances %s" % (txs, left))
    except Exception as e:
        ok("pre-fork 2-of-3 wallet sweep_all after v18", False, str(e)[:300])

    # single-signer wallet still works
    try:
        r = w("single", "transfer", {"destinations": [{"address": S["addr"]["miner"], "amount": ATOMIC}]})
        mine(1)
        inpool, bh, ver, rct, nin = tx_info(r["tx_hash"])
        ok("single-signer transfer after fork", bool(bh) and rct == 7, "tx %s height %s" % (r["tx_hash"], bh))
    except Exception as e:
        ok("single-signer transfer after fork", False, str(e)[:300])
    log("SUMMARY: %d passed, %d failed: %s" % (len(res["pass"]), len(res["fail"]), res["fail"]))

PHASES = [("setup", phase_setup), ("kex", phase_kex), ("fund", phase_fund), ("fork", phase_fork), ("spend", phase_spend)]
if __name__ == "__main__":
    want = sys.argv[1] if len(sys.argv) > 1 else "all"
    for name, fn in PHASES:
        if want == "all" and S.get("done_" + name):
            continue
        if want != "all" and want != name:
            continue
        log("=== phase %s (height %s) ===" % (name, height() if up(DAEMON) else "-"))
        fn()
        S["done_" + name] = True
        save_state(S)
