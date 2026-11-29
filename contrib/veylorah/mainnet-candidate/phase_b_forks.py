"""Phase B: the candidate continues the replayed chain (height 2060, mined by the v0.18 reference) across
testnet v17 = 2100 and v18 = 2120 (release testnet heights; privacy H = 2000).
Checks: v0.18 wallet files opened by the candidate wallet; ring transfer in [H, v17); candidate blocks
2060..2099 accepted by the v0.18 reference and block 2100 rejected (hard fork); FCMP++ transfers and a sweep of
pre-fork outputs after v18; funding validation at the boundaries; restart across the forks; issuance from
genesis; a second node syncs from genesis over P2P; URI scheme (veylorah: emitted, monero: accepted)."""  # VEYLORAH-COMPAT: legacy URI scheme under test
import sys, os, subprocess, shutil, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mc import *
H = "/build/veylorah/contrib/veylorah/mainnet-replay"
L = "phase_b.txt"
def fees_of(n, h):
    b = jr(rpcp(n), "get_block", {"height": h})
    if not b.get("tx_hashes", []): return b, 0
    r = other(rpcp(n), "get_transactions", {"txs_hashes": b.get("tx_hashes", []), "decode_as_json": True})
    return b, sum(json.loads(t["as_json"])["rct_signatures"]["txnFee"] for t in r["txs"])
def tool(*a):
    p = subprocess.run([CAND + "/veylorah_coinbase_tool"] + list(a), capture_output=True, text=True)
    return p.returncode, (p.stdout + p.stderr).strip()

start_node("cand", CAND)
log(L, "candidate: %s ; height %d top %s" % (subprocess.run([CAND + "/veylorahd", "--version"], capture_output=True, text=True).stdout.strip(),
    height("cand"), info("cand")["top_block_hash"]))
# v0.18 wallet files -> candidate wallet (copies; the originals stay with the reference)
src, dst = T + "/wallets-ref", T + "/wallets-cand"
if not os.path.exists(dst): shutil.copytree(src, dst, ignore=shutil.ignore_patterns("*.log"))
wp = start_wallet("cand", CAND, "cand")
openw("cand", "A"); A = w("cand", "get_address")["address"]; ba = w("cand", "get_balance")
openw("cand", "B"); B = w("cand", "get_address")["address"]; bb = w("cand", "get_balance")
log(L, "v0.18 wallet files opened by candidate wallet: A balance %d, B balance %d (expected 14000000000000)" % (ba["balance"], bb["balance"]))

# URI scheme
u = w("cand", "make_uri", {"address": B, "amount": 10**12})["uri"]
p_new = w("cand", "parse_uri", {"uri": u})["uri"]["address"] == B
p_old = w("cand", "parse_uri", {"uri": "monero:" + B})["uri"]["address"] == B  # VEYLORAH-COMPAT: legacy URI scheme under test
bad = jtry(WALLET["cand"], "parse_uri", {"uri": "bitcoin:" + B})
log(L, "URI: make_uri -> %s... ; parse veylorah: %s ; parse legacy monero: %s ; parse bitcoin: rejected=%s" % (u[:20], p_new, p_old, "error" in bad))  # VEYLORAH-COMPAT: legacy URI scheme under test

# ring transfer inside [H, v17)
openw("cand", "A"); r = w("cand", "transfer", {"destinations": [{"address": B, "amount": 2 * 10**12}]})
j = tx_json("cand", r["tx_hash"])
log(L, "h=%d candidate ring transfer A->B tx %s rct_type %s ring %d" % (height("cand"), r["tx_hash"], j["rct_signatures"]["type"], len(j["vin"][0]["key"]["key_offsets"])))
mine_to("cand", 2100, A)   # blocks 0..2099 (v16)
mine_to("cand", 2101, A)   # block 2100 = first v17 block

# candidate -> v0.18 reference: blocks 2060..2099 accepted, 2100 (v17) rejected
start_node("ref", REFBIN)
ok = 0; first = height("ref")
for h in range(first, 2100):
    blob = jr(rpcp("cand"), "get_block", {"height": h})["blob"]
    for th in jr(rpcp("cand"), "get_block", {"height": h}).get("tx_hashes", []):
        tx = other(rpcp("cand"), "get_transactions", {"txs_hashes": [th]})["txs"][0]["as_hex"]
        other(rpcp("ref"), "send_raw_transaction", {"tx_as_hex": tx, "do_not_relay": True})
    rr = jtry(rpcp("ref"), "submit_block", [blob]); ok += "error" not in rr
v17blob = jr(rpcp("cand"), "get_block", {"height": 2100})["blob"]
rj = jtry(rpcp("ref"), "submit_block", [v17blob])
same = jr(rpcp("ref"), "get_block_header_by_height", {"height": 2099})["block_header"]["hash"] == \
       jr(rpcp("cand"), "get_block_header_by_height", {"height": 2099})["block_header"]["hash"]
log(L, "v0.18 reference accepted candidate blocks %d..2099: %d/%d, hash 2099 equal %s ; v17 block 2100 rejected by v0.18: %s"
    % (first, ok, 2100 - first, same, "error" in rj))
rc, out = subprocess.run(["python3", H + "/replay_compare.py", "127.0.0.1:%d" % rpcp("ref"), "127.0.0.1:%d" % rpcp("cand"), "2100"],
                         capture_output=True, text=True).returncode, ""
log(L, "replay_compare reference vs candidate [0,2100): rc=%d" % rc)
stop_node("ref")

# cross v18, FCMP++ transfers
mine_to("cand", 2122, A)   # through block 2121 (v18 from 2120)
for h in (2099, 2100, 2119, 2120, 2121):
    hd = jr(rpcp("cand"), "get_block_header_by_height", {"height": h})["block_header"]
    b, fee = fees_of("cand", h)
    rc, out = tool("inspect", "testnet", b["blob"], str(fee))
    log(L, "block %d major %d minor %d ; coinbase_tool inspect: %s" % (h, hd["major_version"], hd["minor_version"],
        "PASS" if "PASS" in out and rc == 0 else "rc=%d %s" % (rc, out[-200:])))
mine_to("cand", 2185, A)  # unlock coinbases and the ring-era outputs
openw("cand", "A")
t0 = time.time(); r = w("cand", "transfer", {"destinations": [{"address": B, "amount": 3 * 10**12}]}); dt = time.time() - t0
j = tx_json("cand", r["tx_hash"])
log(L, "FCMP++ transfer A->B tx %s inputs %d outputs %d rct_type %s fee %d build+prove %.1fs" % (r["tx_hash"], len(j["vin"]), len(j["vout"]), j["rct_signatures"]["type"], r["fee"], dt))
mine_to("cand", height("cand") + 2, A)
openw("cand", "B"); inc = w("cand", "incoming_transfers", {"transfer_type": "available"}).get("transfers", [])
pre = [x for x in inc if x["block_height"] < 2100]
t0 = time.time(); s = w("cand", "sweep_all", {"address": A}); dt = time.time() - t0
types = [tx_json("cand", t)["rct_signatures"]["type"] for t in s["tx_hash_list"]]
log(L, "B sweep_all after v18: %d available outputs (%d from before v17, ring era); %d txs rct_types %s ; %.1fs" % (len(inc), len(pre), len(types), types, dt))
mine_to("cand", height("cand") + 12, A)
openw("cand", "B"); left = w("cand", "get_balance")
conf = [other(rpcp("cand"), "get_transactions", {"txs_hashes": [t]})["txs"][0].get("block_height") for t in s["tx_hash_list"]]
log(L, "sweep mined at heights %s ; B balance after sweep %d" % (conf, left["balance"]))

# restart across the forks
top = info("cand")["top_block_hash"]; stop_node("cand"); start_node("cand", CAND)
log(L, "restart at height %d: same top %s" % (height("cand"), info("cand")["top_block_hash"] == top))
mine_to("cand", height("cand") + 3, A)
stop_wallet("cand", wp)

# issuance from genesis across v16 -> v17 -> v18 (includes ring and FCMP++ fees)
out = subprocess.run(["python3", H + "/issuance.py", "127.0.0.1:%d" % rpcp("cand")], capture_output=True, text=True).stdout
log(L, "issuance.py on candidate:\n  " + "\n  ".join(out.strip().splitlines()))
hf = jr(rpcp("cand"), "hard_fork_info")
log(L, "hard_fork_info: version %d earliest_height %d" % (hf["version"], hf["earliest_height"]))

# second candidate node syncs from genesis over loopback P2P
stop_node("cand"); start_node("cand", CAND, offline=False, peers=("node2",))
t0 = time.time(); start_node("node2", CAND, offline=False, peers=("cand",))
while info("node2")["height"] < info("cand")["height"] and time.time() - t0 < 1800: time.sleep(2)
a, c = info("cand"), info("node2")
log(L, "node2 synced from genesis over loopback P2P: height %d in %.1fs, top equal %s" % (c["height"], time.time() - t0, a["top_block_hash"] == c["top_block_hash"]))
rc = subprocess.run(["python3", H + "/replay_compare.py", "127.0.0.1:%d" % rpcp("cand"), "127.0.0.1:%d" % rpcp("node2")], capture_output=True, text=True)
log(L, "replay_compare cand vs node2: " + rc.stdout.strip().splitlines()[-1])
stop_node("node2"); stop_node("cand")
logtxt = open(T + "/cand/veylorahd.log").read()
log(L, "daemon log uses VEYLORAH_RANDOMX_FULL_MEM in its RandomX hint: %s ; MONERO_RANDOMX in log: %s" % ("VEYLORAH_RANDOMX_FULL_MEM" in logtxt, "MONERO_RANDOMX" in logtxt))  # VEYLORAH-COMPAT: checks the legacy name is gone from the log
