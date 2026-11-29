"""Phase A1: build a short private testnet chain with the REFERENCE binary (v0.18 + miner privacy, the binary
mainnet runs from block 10000): ring (CLSAG) transfers before the privacy height (testnet H=2000) and inside
[H, v17); stop at height 2060 < candidate testnet v17 = 2100."""
import sys, os, subprocess
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mc import *

END = int(sys.argv[1]) if len(sys.argv) > 1 else 2060
start_node("ref", REFBIN)
log("phase_a.txt", "reference: %s ; genesis %s" % (subprocess.run([REFBIN + "/veylorahd", "--version"], capture_output=True, text=True).stdout.strip(),
    jr(rpcp("ref"), "get_block_header_by_height", {"height": 0})["block_header"]["hash"]))
wp = start_wallet("ref", REFBIN, "ref")
A, B = mkwallet("ref", "A"), mkwallet("ref", "B")
plan = [(200, 1), (600, 2), (1200, 1), (1990, 2), (2030, 1)]   # (height, number of transfers A->B)
for h, k in plan:
    mine_to("ref", h, A)
    openw("ref", "A")
    for _ in range(k):
        r = w("ref", "transfer", {"destinations": [{"address": B, "amount": 2 * 10**12}]})
        j = tx_json("ref", r["tx_hash"])
        log("phase_a.txt", "h=%d ring transfer A->B tx %s fee %d ring %d rct_type %s" % (h, r["tx_hash"], r["fee"],
            len(j["vin"][0]["key"]["key_offsets"]), j["rct_signatures"]["type"]))
    mine_to("ref", height("ref") + 2, A)
mine_to("ref", END, A)
openw("ref", "B"); b = w("ref", "get_balance")
log("phase_a.txt", "reference chain height %d top %s ; B balance %d" % (height("ref"), info("ref")["top_block_hash"], b["balance"]))
stop_wallet("ref", wp)
stop_node("ref")
