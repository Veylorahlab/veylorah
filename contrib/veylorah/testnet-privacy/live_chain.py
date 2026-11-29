import sys, os, time, json
sys.path.insert(0, os.path.dirname(__file__))
import vt
vt.DAEMON = "http://127.0.0.1:48381"; vt.WALLET = "http://127.0.0.1:48391"
from vt import *
vt.EVID = "/build/vtest2/evidence"
for n in []:
    vt.wrpc("create_wallet", {"filename": n, "password": "", "language": "English"}); vt.wrpc("close_wallet")
vt.open_wallet("LA"); A = vt.wrpc("get_address")["address"]
vt.open_wallet("LB"); B = vt.wrpc("get_address")["address"]
vt.mine_to(100, A)
vt.open_wallet("LA"); vt.wrpc("refresh")
for amt in (50, 20):
    r = vt.wrpc("transfer", {"destinations": [{"address": B, "amount": amt * 10**12}]})
    vt.log("interop_live_to_new.txt", "live wallet transfer LA->LB %d: tx %s" % (amt, r["tx_hash"]))
vt.mine_to(115, A)
vt.open_wallet("LB"); vt.wrpc("refresh")
r = vt.wrpc("transfer", {"destinations": [{"address": A, "amount": 10 * 10**12}]})
vt.log("interop_live_to_new.txt", "live wallet transfer LB->LA 10: tx %s" % r["tx_hash"])
vt.mine_to(130, A)
vt.log("interop_live_to_new.txt", "live chain height %d" % vt.height())
