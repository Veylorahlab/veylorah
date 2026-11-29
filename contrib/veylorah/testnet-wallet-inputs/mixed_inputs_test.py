"""Regression test: TWO PAYMENTS (owner decision 25 Nov 2026).

A Veylorah wallet never spends pre-v17 (pre-Carrot) outputs and Carrot outputs in the same
transaction. When no single group can pay, the payment is sent as several transactions, each
spending only one group, which together deliver the requested amount(s) to the same
destination(s). sweep_all sweeps each group separately.

Private, offline testnet on 127.0.0.1 only, release testnet heights of the build under test
(miner privacy 2000, v17 = 2100, v18 = 2120; override with env V17 / V18).

Checks, at v17 and at v18:
  * wallet-rpc transfer       -> refused, and the message names the parts and the total fee
  * wallet-rpc transfer_split -> >= 2 transactions (v18: two destinations)
  * wallet-cli transfer       -> one confirmation prompt listing the parts and the total fee
  * wallet-rpc sweep_all      -> one sweep per group (v18)
For every transaction: its key images are mapped to the sender's outputs, and the group of each
spent output is read from the transaction that created it (coinbase below v17 or a ring tx =
pre-v17; coinbase from v17 or an FCMP++ tx = Carrot). No transaction may contain both.
Every destination must receive exactly the requested amount (sum over the parts).

Usage: mixed_inputs_test.py BIN_DIR WORK_DIR
"""
import json, os, re, subprocess, sys, time, urllib.request

BIN, T = sys.argv[1], sys.argv[2]
EV = os.path.join(T, "evidence"); os.makedirs(EV, exist_ok=True)
NODE_P2P, NODE_RPC, WP = 49480, 49481, 49490
V17, V18 = int(os.environ.get("V17", "2100")), int(os.environ.get("V18", "2120"))
COIN = 10**12
SEND_FRACTION = 0.97          # "nearly the whole balance"
FAIL = []

def post(url, payload, timeout=7200):
    return json.loads(urllib.request.urlopen(urllib.request.Request(url, json.dumps(payload).encode(),
        {"Content-Type": "application/json"}), timeout=timeout).read())
def jtry(port, m, p=None, timeout=7200):
    return post("http://127.0.0.1:%d/json_rpc" % port, {"jsonrpc": "2.0", "id": "0", "method": m, "params": p or {}}, timeout)
def jr(port, m, p=None, timeout=7200):
    r = jtry(port, m, p, timeout)
    if "error" in r: raise RuntimeError("%s: %s" % (m, r["error"]))
    return r["result"]
def other(path, p=None): return post("http://127.0.0.1:%d/%s" % (NODE_RPC, path), p or {})
def w(m, p=None): return jr(WP, m, p)
def log(text):
    open(os.path.join(EV, "mixed_inputs.txt"), "a").write(text.rstrip() + "\n"); print(text, flush=True)
def check(cond, what):
    log("  [%s] %s" % ("PASS" if cond else "FAIL", what))
    if not cond: FAIL.append(what)
def height(): return jr(NODE_RPC, "get_info")["height"]
def hf(): return jr(NODE_RPC, "hard_fork_info")

def start_node():
    try:
        height(); raise RuntimeError("a node already answers on 127.0.0.1:%d; stop it first" % NODE_RPC)
    except OSError:
        pass
    d = os.path.join(T, "node"); os.makedirs(d, exist_ok=True)
    subprocess.run([BIN + "/veylorahd", "--testnet", "--offline", "--non-interactive", "--data-dir", d,
        "--log-file", d + "/veylorahd.log", "--p2p-bind-ip", "127.0.0.1", "--p2p-bind-port", str(NODE_P2P),
        "--rpc-bind-ip", "127.0.0.1", "--rpc-bind-port", str(NODE_RPC), "--no-zmq", "--no-igd",
        "--disable-dns-checkpoints", "--fixed-difficulty", "1", "--detach", "--pidfile", d + ".pid"], capture_output=True)
    NODE["started"] = True
    for _ in range(120):
        try: height(); return
        except Exception: time.sleep(1)
    raise RuntimeError("node did not start")
NODE = {"started": False}
def stop_node():
    if not NODE["started"]: return
    NODE["started"] = False
    pidf = os.path.join(T, "node.pid"); pid = int(open(pidf).read().strip()) if os.path.exists(pidf) else None
    try: other("stop_daemon")
    except Exception: pass
    for _ in range(300):
        if pid is None or not os.path.exists("/proc/%d" % pid): break
        time.sleep(1)

WALLET = {"proc": None, "open": None}
WD = os.path.join(T, "wallets")
def start_wallet():
    if WALLET["proc"]: return
    os.makedirs(WD, exist_ok=True)
    WALLET["proc"] = subprocess.Popen([BIN + "/veylorah-wallet-rpc", "--testnet", "--daemon-address", "127.0.0.1:%d" % NODE_RPC,
        "--trusted-daemon", "--rpc-bind-ip", "127.0.0.1", "--rpc-bind-port", str(WP), "--disable-rpc-login",
        "--wallet-dir", WD, "--log-file", WD + "/wallet-rpc.log", "--log-level", "1", "--non-interactive"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    WALLET["open"] = None
    for _ in range(60):
        try: w("get_version"); return
        except Exception: time.sleep(1)
    raise RuntimeError("wallet rpc did not start")
def stop_wallet():
    p = WALLET["proc"]
    if not p: return
    try: w("close_wallet")
    except Exception: pass
    try: jtry(WP, "stop_wallet")
    except Exception: pass
    try: p.wait(60)
    except Exception: p.kill()
    WALLET["proc"] = None; WALLET["open"] = None
def closew():
    try: w("close_wallet")
    except Exception: pass
    WALLET["open"] = None
def openw(name):
    if WALLET["open"] != name:
        closew()
        w("open_wallet", {"filename": name, "password": ""}); WALLET["open"] = name
    w("refresh")

def mine(n_blocks, addr):
    for _ in range(n_blocks):
        t = jr(NODE_RPC, "get_block_template", {"wallet_address": addr, "reserve_size": 8})
        r = jtry(NODE_RPC, "submit_block", [t["blocktemplate_blob"]])
        if "error" in r: raise RuntimeError("submit_block %r" % r)
def mine_until(h, addr):
    while height() < h: mine(1, addr)

TXJ = {}
def tx_json(txid):
    if txid not in TXJ:
        r = other("get_transactions", {"txs_hashes": [txid], "decode_as_json": True})["txs"][0]
        TXJ[txid] = (json.loads(r["as_json"]), r.get("block_height"))
    return TXJ[txid][0]
def tx_group(txid):
    """Group of the outputs a transaction created: 'pre-v17' or 'Carrot'."""
    j = tx_json(txid); h = TXJ[txid][1]
    if "gen" in j["vin"][0]:
        return "Carrot" if h >= V17 else "pre-v17"
    return "Carrot" if j.get("rct_signatures", {}).get("type", 0) >= 7 else "pre-v17"
def key_images(txid):
    kis = []
    for vin in tx_json(txid)["vin"]:
        k = vin.get("key") or vin.get("fcmp_pp") or {}
        kis.append(k.get("k_image"))
    return kis

def outputs(name):
    openw(name)
    return w("incoming_transfers", {"transfer_type": "all"}).get("transfers", [])
def groups(name):
    g = {"pre-v17": [], "Carrot": []}
    for t in outputs(name):
        if t.get("spent") or not t.get("unlocked", True): continue
        g[tx_group(t["tx_hash"])].append(t)
    return g
def describe(g):
    return ", ".join("%s %d outputs %.6f" % (k, len(v), sum(x["amount"] for x in v) / COIN) for k, v in g.items())

def prove_unmixed(sender, txids):
    """From each tx's inputs: map key images to the sender's outputs and their creating tx's group."""
    by_ki = {t["key_image"]: t for t in outputs(sender)}
    seen = []
    for txid in txids:
        j = tx_json(txid); kis = key_images(txid)
        gs = {}
        for ki in kis:
            o = by_ki.get(ki)
            gs.setdefault(tx_group(o["tx_hash"]) if o else "UNKNOWN", []).append(o["amount"] if o else 0)
        desc = ", ".join("%s %d inputs %.6f" % (k, len(v), sum(v) / COIN) for k, v in sorted(gs.items()))
        log("  tx %s: rct_type %d, %d inputs, %d outputs, fee %.6f; inputs: %s"
            % (txid, j["rct_signatures"]["type"], len(kis), len(j["vout"]), j["rct_signatures"]["txnFee"] / COIN, desc))
        check("UNKNOWN" not in gs, "tx %s: every key image is one of %s's outputs" % (txid[:16], sender))
        check(len(gs) == 1, "tx %s spends only one group (%s)" % (txid[:16], "/".join(gs)))
        seen += list(gs)
    return seen

def confirm(sender, txids, expect):
    """Mine until every part is in a block, prove no mixing, check each destination got its full amount.
    (A locally relayed tx enters block templates only after its Dandelion++ embargo, so a part sent
    a moment ago may need another block.)"""
    for _ in range(30):
        mine(1, ADDR["C"])
        sts = [other("get_transactions", {"txs_hashes": [t]})["txs"][0] for t in txids]
        if not any(st["in_pool"] for st in sts): break
        time.sleep(3)
    for txid, st in zip(txids, sts):
        check(not st["in_pool"], "tx %s in block %s" % (txid[:16], st.get("block_height")))
    seen = prove_unmixed(sender, txids)
    if len(txids) > 1:
        check(set(seen) == {"pre-v17", "Carrot"}, "the parts spend different groups: %s" % ", ".join(seen))
    for dest, amount in expect.items():
        openw(dest)
        got = [t for t in w("get_transfers", {"in": True}).get("in", []) if t["txid"] in txids]
        total = sum(t["amount"] for t in got)
        log("  %s received %.12f in %d transfer(s); requested %.12f" % (dest, total / COIN, len(got), amount / COIN))
        check(total == amount, "%s received the full requested amount" % dest)

def scenario(name, extra_frac=SEND_FRACTION):
    h = height(); ver = hf()["version"]
    openw(name); bal = w("get_balance"); unlocked = bal["unlocked_balance"]
    g = groups(name)
    amount = int(unlocked * extra_frac) // 10**8 * 10**8
    biggest = max(sum(x["amount"] for x in v) for v in g.values())
    log("unlocked %.6f; groups: %s" % (unlocked / COIN, describe(g)))
    log("amount %.6f; largest single group %.6f -> no single group can pay: %s" % (amount / COIN, biggest / COIN, amount > biggest))
    assert amount > biggest and all(g.values()), "scenario does not need both groups"
    return amount

def rpc_transfer_refusal(name, dest, amount):
    r = jtry(WP, "transfer", {"destinations": [{"address": ADDR[dest], "amount": amount}], "priority": 0})
    msg = r.get("error", {}).get("message", "")
    log("wallet-rpc transfer: %s" % (("REFUSED: " + msg) if msg else "SENT (unexpected)"))
    check("error" in r and "pre-v17 and Carrot outputs are never spent in the same transaction" in msg
          and "total fee" in msg and "part 2" in msg, "transfer refuses with the parts and the total fee")

def rpc_transfer_split(name, dests):
    t0 = time.time()
    r = w("transfer_split", {"destinations": [{"address": ADDR[d], "amount": a} for d, a in dests], "priority": 0})
    log("wallet-rpc transfer_split: %d transaction(s) in %.1f s: amounts %s, fees %s (total fee %.6f)"
        % (len(r["tx_hash_list"]), time.time() - t0, [a / COIN for a in r["amount_list"]],
           [f / COIN for f in r["fee_list"]], sum(r["fee_list"]) / COIN))
    check(len(r["tx_hash_list"]) >= 2, "paid in >= 2 transactions")
    check(sum(r["amount_list"]) == sum(a for _, a in dests), "the parts together send the requested total")
    return r["tx_hash_list"]

def cli_transfer(name, dest, amount):
    closew()
    args = [BIN + "/veylorah-wallet-cli", "--testnet", "--wallet-file", os.path.join(WD, name), "--password", "",
            "--daemon-address", "127.0.0.1:%d" % NODE_RPC, "--trusted-daemon", "--log-file", os.path.join(WD, "cli.log"),
            "--command", "transfer", ADDR[dest], "%.12f" % (amount / COIN)]
    p = subprocess.run(args, input="\ny\n", capture_output=True, text=True, timeout=3600)
    out = p.stdout + p.stderr
    open(os.path.join(EV, "cli-%s.txt" % name), "w").write(out)
    prompts = out.count("Is this okay?")
    lines = [l for l in out.splitlines() if re.search(r"Transaction \d+/\d+|Sends |This payment|Is this okay|Transaction successfully submitted", l)]
    log("wallet-cli transfer rc=%d:\n    " % p.returncode + "\n    ".join(l.strip() for l in lines))
    check(prompts == 1, "exactly one confirmation prompt (%d)" % prompts)
    check("This payment is sent as" in out and "total fee" in out, "the prompt names the parts and the total fee")
    txids = re.findall(r"<([0-9a-f]{64})>", out)
    check(len(txids) >= 2, "%d transactions submitted after one confirmation" % len(txids))
    return txids

def rpc_sweep_all(name, dest):
    g = groups(name)
    log("groups before sweep: %s" % describe(g))
    r = w("sweep_all", {"address": ADDR[dest]})
    log("wallet-rpc sweep_all: %d transaction(s), amounts %s, total fee %.6f"
        % (len(r["tx_hash_list"]), [a / COIN for a in r["amount_list"]], sum(r["fee_list"]) / COIN))
    check(len(r["tx_hash_list"]) >= 2, "one sweep per group")
    return r["tx_hash_list"], sum(r["amount_list"])

ADDR = {}
def main():
    log("# TWO PAYMENTS regression, %s\n# bin: %s\n# testnet v17 = %d, v18 = %d" % (time.strftime("%Y-%m-%d %H:%M:%S UTC", time.gmtime()), BIN, V17, V18))
    start_node(); start_wallet()
    names = ("A", "F", "D", "G", "E", "B", "H", "C")
    for n in names:
        if not os.path.exists(os.path.join(WD, n)):
            w("create_wallet", {"filename": n, "password": "", "language": "English"}); WALLET["open"] = n
        openw(n); ADDR[n] = w("get_address")["address"]
    log("senders: A (v17 cli transfer), F (v17 rpc transfer + transfer_split), D (v18 transfer_split, two destinations), "
        "G (v18 rpc transfer + cli transfer), E (v18 sweep_all); recipients B, H; C filler miner")

    # before v17: pre-v17 coinbase outputs for every sender
    h0 = height()
    for n, k in (("A", 25), ("F", 25), ("D", 25), ("G", 25), ("E", 15)):
        mine(k, ADDR[n])
    mine_until(V17 - 15, ADDR["C"])
    for n in ("A", "F"):
        openw(n); r = w("transfer", {"destinations": [{"address": ADDR[n], "amount": 10 * COIN}]})
        j = tx_json(r["tx_hash"])
        log("v%d height %d: %s ring self-send 10 VEY: rct_type %d, ring size %d" % (hf()["version"], height(), n, j["rct_signatures"]["type"], len(j["vin"][0]["key"]["key_offsets"])))
    mine_until(V17, ADDR["C"])
    log("height %d: hard fork v%d" % (height(), hf()["version"]))

    # first v17 block: FCMP++ self-sends from A and F create Carrot outputs (unlock after 10 blocks);
    # then Carrot coinbase for D, G, E (unlocks after 60 blocks, after v18)
    for n in ("A", "F"):
        openw(n); bal = w("get_balance")["unlocked_balance"]
        amt = int(bal * 0.4) // 10**8 * 10**8
        r = w("transfer", {"destinations": [{"address": ADDR[n], "amount": amt}]})
        j = tx_json(r["tx_hash"])
        log("v%d height %d: %s FCMP++ self-send %.6f (-> Carrot outputs): rct_type %d, %d inputs" % (hf()["version"], height(), n, amt / COIN, j["rct_signatures"]["type"], len(j["vin"])))
    mine(1, ADDR["C"])
    for n in ("D", "G", "E"):
        mine(3, ADDR[n])
    mine(1, ADDR["C"])
    assert hf()["version"] == 17, "v17 window too short"

    log("\n== v17 (height %d): A, wallet-cli transfer" % height())
    amt = scenario("A"); txids = cli_transfer("A", "B", amt); confirm("A", txids, {"B": amt})
    log("\n== v17 (height %d): F, wallet-rpc transfer, then transfer_split" % height())
    assert hf()["version"] == 17, "v17 window too short for F"
    amt = scenario("F"); rpc_transfer_refusal("F", "B", amt)
    txids = rpc_transfer_split("F", [("B", amt)]); confirm("F", txids, {"B": amt})

    # v18: Carrot coinbase of D/G/E unlocks (60 blocks after it was mined)
    mine_until(V17 + 12 + 62, ADDR["C"])
    assert hf()["version"] == 18
    log("\nheight %d: hard fork v%d" % (height(), hf()["version"]))

    log("\n== v18 (height %d): D, wallet-rpc transfer_split to two destinations" % height())
    amt = scenario("D"); a_b = amt // 2 // 10**8 * 10**8; a_h = amt - a_b
    txids = rpc_transfer_split("D", [("B", a_b), ("H", a_h)]); confirm("D", txids, {"B": a_b, "H": a_h})
    log("\n== v18 (height %d): G, wallet-rpc transfer, then wallet-cli transfer" % height())
    amt = scenario("G"); rpc_transfer_refusal("G", "H", amt)
    txids = cli_transfer("G", "H", amt); confirm("G", txids, {"H": amt})
    log("\n== v18 (height %d): E, wallet-rpc sweep_all" % height())
    txids, swept = rpc_sweep_all("E", "B"); confirm("E", txids, {"B": swept})
    openw("E"); left = w("get_balance")
    log("  E after sweep_all: balance %.12f (unswept dust, if any)" % (left["balance"] / COIN))

    stop_wallet(); stop_node()
    log("\nRESULT: %s (%d failed checks)" % ("PASS" if not FAIL else "FAIL", len(FAIL)))
    for f in FAIL: log("  failed: " + f)
    return 0 if not FAIL else 1

if __name__ == "__main__":
    try: sys.exit(main())
    finally:
        stop_wallet(); stop_node()
