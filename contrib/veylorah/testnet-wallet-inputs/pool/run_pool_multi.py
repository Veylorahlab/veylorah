"""Drive the pool v3 binary against mockwallet_multi.py (3 modes) with a real offline testnet node
for templates. Fresh copy of the pool-v3 captest database per mode, miner balance set to 100 VEY."""
import json, os, shutil, struct, subprocess, sys, time, lmdb, urllib.request
POOL = "/build/pool-v3/pkgbuild/pool-source/build/release/monero-pool"
SRCDB = "/build/pool-v3/test/captest/pooldata"
NODEBIN = sys.argv[1]; T = sys.argv[2]; os.makedirs(T, exist_ok=True)
HERE = os.path.dirname(os.path.abspath(__file__))
OUT = open(os.path.join(T, "pool-multi-tx.txt"), "w")
def log(s): OUT.write(s + "\n"); OUT.flush(); print(s, flush=True)
def node_up():
    try:
        urllib.request.urlopen(urllib.request.Request("http://127.0.0.1:49681/json_rpc", json.dumps({"jsonrpc":"2.0","id":"0","method":"get_info"}).encode()), timeout=3).read(); return True
    except Exception: return False
nd = os.path.join(T, "node")
node = subprocess.Popen([NODEBIN + "/veylorahd", "--testnet", "--offline", "--non-interactive", "--data-dir", nd,
    "--p2p-bind-ip", "127.0.0.1", "--p2p-bind-port", "49680", "--rpc-bind-ip", "127.0.0.1", "--rpc-bind-port", "49681",
    "--no-zmq", "--no-igd", "--disable-dns-checkpoints", "--log-file", nd + ".log"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
for _ in range(90):
    if node_up(): break
    time.sleep(1)
CONF = open("/build/pool-v3/test/captest/pool.conf").read()
def dbdump(d):
    env = lmdb.open(d, max_dbs=10, readonly=True, lock=False)
    r = {}
    with env.begin() as t:
        for name in ("balance", "payments", "properties"):
            db = env.open_db(name.encode(), txn=t, create=False)
            r[name] = [(k, v) for k, v in t.cursor(db=db)]
    env.close(); return r
log("# pool v3 binary %s" % subprocess.run(["sha256sum", POOL], capture_output=True, text=True).stdout.split()[0])
ok_all = True
for mode in ("ok2", "lost", "partial"):
    d = os.path.join(T, mode); shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
    shutil.copy(os.path.join(SRCDB, "data.mdb"), d)
    env = lmdb.open(d, max_dbs=10)
    with env.begin(write=True) as t:
        db = env.open_db(b"balance", txn=t)
        k = next(iter(t.cursor(db=db)))[0]
        t.put(k, struct.pack("<Q", 100 * 10**12), db=db)
    env.close()
    before = dbdump(d); addr = k.rstrip(b"\0").decode()
    conf = CONF.replace("/build/pool-v3/test/captest/pool.log", d + "/pool.log").replace("/build/pool-v3/test/captest/pooldata", d)
    conf = conf.replace("wallet-rpc-timeout = 30", "wallet-rpc-timeout = 3") + "\npending-payout-settle = 0\n"
    open(d + "/pool.conf", "w").write(conf)
    mw = subprocess.Popen([sys.executable, "-I", os.path.join(HERE, "mockwallet_multi.py"), "49884", d + "/wallet.jsonl", mode])
    time.sleep(1)
    p = subprocess.Popen([POOL, "-c", d + "/pool.conf"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(45); p.terminate(); p.wait(30); mw.terminate()
    after = dbdump(d)
    calls = [json.loads(l) for l in open(d + "/wallet.jsonl")] if os.path.exists(d + "/wallet.jsonl") else []
    n_split = sum(1 for c in calls if c["method"] == "transfer_split")
    bal = struct.unpack("<Q", after["balance"][0][1])[0]
    paid = sorted(k.decode() for k, _ in after["properties"] if k.startswith(b"paidtx:")) 
    new_paid = [x for x in paid if x not in [k.decode() for k, _ in before["properties"]]]
    new_pay = len(after["payments"]) - len(before["payments"])
    plog = [l.rstrip() for l in open(d + "/pool.log") if "ayout" in l or "CRITICAL" in l]
    log("\n## mode %s (miner %s..., balance set to 100 VEY)" % (mode, addr[:8]))
    for l in plog: log("  " + l[l.find("src/"):] if "src/" in l else "  " + l)
    log("  wallet calls: %s" % ", ".join("%s%s" % (c["method"], ("(" + ",".join(c.get("returned", [])) + ")") if "returned" in c else "") for c in calls))
    log("  transfer_split calls %d; balance after %.12f; payment rows added %d; new paidtx records %s" % (n_split, bal / 1e12, new_pay, [x[7:15] for x in new_paid]))
    if mode in ("ok2", "lost"):
        ok = n_split == 1 and bal == 0 and new_pay == 1 and len(new_paid) == 2
        log("  expected: one transfer_split, both tx hashes recorded, one payment row, balance 0, no resend -> %s" % ("PASS" if ok else "FAIL"))
    else:
        paused = any("partly match" in l for l in plog)
        ok = n_split == 1 and new_pay == 0 and paused
        log("  expected: no resend, no payment row, payouts paused for the operator (partial send) -> %s" % ("PASS" if ok else "FAIL"))
    ok_all &= ok
node.terminate(); node.wait(60)
log("\nRESULT: %s" % ("PASS" if ok_all else "FAIL"))
