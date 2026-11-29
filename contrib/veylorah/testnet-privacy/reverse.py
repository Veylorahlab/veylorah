"""Privacy-patch (v0.18-based, H=100) node mines its own chain; a fresh FCMP-branch
QA node replays it. Templates are compared before and after H."""
import sys, os, subprocess, json
sys.path.insert(0, os.path.dirname(__file__))
import vt
PRIV = "http://127.0.0.1:48181"; MINE = "http://127.0.0.1:48481"
vt.DAEMON = PRIV; vt.WALLET = "http://127.0.0.1:48191"
def L(t): vt.log("reverse.txt", t)
for n in ["LA", "LB"]:
    vt.wrpc("create_wallet", {"filename": n, "password": "", "language": "English"}); vt.wrpc("close_wallet")
vt.open_wallet("LA"); A = vt.wrpc("get_address")["address"]
vt.open_wallet("LB"); B = vt.wrpc("get_address")["address"]
def replay(a, b):
    out = subprocess.run(["python3", os.path.join(os.path.dirname(__file__), "replay.py"), "48181", "48481", str(a), str(b)], capture_output=True, text=True).stdout
    L("replay privacy-patch blocks %d..%d into FCMP-branch node:\n%s" % (a, b, out.strip()))
def compare(tag):
    tp = vt.rpc("get_block_template", {"wallet_address": A, "reserve_size": 8}, url=PRIV)
    tm = vt.rpc("get_block_template", {"wallet_address": A, "reserve_size": 8}, url=MINE)
    rc, out = vt.tool("samelayout", tm["blocktemplate_blob"], tp["blocktemplate_blob"])
    L("[%s] template height %d/%d reserved_offset %d/%d\n%s" % (tag, tm["height"], tp["height"], tm["reserved_offset"], tp["reserved_offset"], out.strip()))
    return tm
vt.mine_to(60, A)
replay(1, 59)
tm = compare("pre-H, height 60")
rc, bad = vt.tool("tamper", "priv-early", "testnet", tm["blocktemplate_blob"], A)
r = vt.rpc_try("submit_block", [bad.strip()], url=MINE)
L("priv-early (new layout at h=60 < H) on FCMP-branch node: submit_block -> %s" % json.dumps(r.get("error", r.get("result"))))
r = vt.rpc_try("submit_block", [bad.strip()], url=PRIV)
L("priv-early (new layout at h=60 < H) on privacy-patch node: submit_block -> %s" % json.dumps(r.get("error", r.get("result"))))
vt.mine_to(90, A)
vt.open_wallet("LA"); vt.wrpc("refresh")
r = vt.wrpc("transfer", {"destinations": [{"address": B, "amount": 40 * 10**12}]})
L("privacy-patch wallet transfer LA->LB 40: tx %s" % r["tx_hash"])
vt.mine_to(160, A)
replay(60, 159)
compare("[H, v17), height 160")
L("privacy-patch chain height %d" % vt.height())
