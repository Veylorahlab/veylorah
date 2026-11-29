"""Portable-build smoke: mine through H=60, v17=120, v18=140; one FCMP++ transfer; second node syncs."""
import sys, os, json, time
sys.path.insert(0, os.path.dirname(__file__))
from suite import *
start_node(1)
log("smoke.txt", "binary %s ; genesis %s" % (subprocess.run([BIN + "/veylorahd", "--version"], capture_output=True, text=True).stdout.strip(),
    jr(N[1][1], "get_block_header_by_height", {"height": 0})["block_header"]["hash"]))
wp = start_wallet()
addr = {}
for n in ["W1", "W2"]:
    w("create_wallet", {"filename": n, "password": "", "language": "English"}); addr[n] = w("get_address")["address"]; w("close_wallet")
for t in (59, 61, 119, 121, 139, 141, 215):
    mine_to(1, t, addr["W1"])
    hf = jr(N[1][1], "hard_fork_info")["version"]
    log("smoke.txt", "height %d hard fork %d top %s" % (height(1), hf, info(1)["top_block_hash"][:16]))
openw("W1")
t0 = time.time(); r = w("transfer", {"destinations": [{"address": addr["W2"], "amount": 3 * 10**12}]}); dt = time.time() - t0
j = json.loads(other(N[1][1], "get_transactions", {"txs_hashes": [r["tx_hash"]], "decode_as_json": True})["txs"][0]["as_json"])
log("smoke.txt", "FCMP++ transfer W1->W2: tx %s inputs %d outputs %d rct_type %s build+prove %.1fs" % (r["tx_hash"], len(j["vin"]), len(j["vout"]), j["rct_signatures"]["type"], dt))
mine_to(1, height(1) + 11, addr["W1"])
openw("W2"); b = w("get_balance")
log("smoke.txt", "W2 balance %d unlocked %d (expected 3000000000000)" % (b["balance"], b["unlocked_balance"]))
stop_wallet(wp)
stop_node(1)
start_node(1, offline=False, peers=(2,)); t0 = time.time(); start_node(2, offline=False, peers=(1,))
while info(2)["height"] < info(1)["height"] and time.time() - t0 < 1800: time.sleep(2)
a, c = info(1), info(2)
log("smoke.txt", "node2 synced from genesis over loopback P2P: height %d in %.1fs, top equal %s ; non-loopback testnet-port connections: %s" % (
    c["height"], time.time() - t0, a["top_block_hash"] == c["top_block_hash"], remote_conns() or "none"))
cs = [jr(N[k][1], "get_coinbase_tx_sum", {"height": 0, "count": a["height"]})["emission_amount"] for k in (1, 2)]
log("smoke.txt", "emission node1/node2 %s equal=%s" % (cs, cs[0] == cs[1]))
stop_node(2); stop_node(1)
