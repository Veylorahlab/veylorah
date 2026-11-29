"""Phase A3: re-test of the harness after the two fixes found in phase A2 (testnet chain dir not detected as a
foreign chain; import verification failure reported only as a stall)."""
import sys, os, subprocess
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mc import *
H = "/build/veylorah/contrib/veylorah/mainnet-replay"
def run(args):
    p = subprocess.run(args, capture_output=True, text=True); return p.returncode, (p.stdout + p.stderr).strip()
def summary(out): return [l for l in out.splitlines() if l.startswith(("FAIL", "RESULT", "IDENTICAL", "ISSUANCE", "range", "model"))]
start_node("ref", REFBIN, offline=False)
common = ["--bin", CAND, "--ref-rpc", "127.0.0.1:%d" % rpcp("ref"), "--nettype", "testnet",
          "--p2p-port", str(NODES["cand"][0]), "--rpc-port", str(NODES["cand"][1]),
          "--daemon-arg", "--fixed-difficulty", "--daemon-arg", "1", "--stall-min", "5", "--timeout-min", "60"]
# foreign chain in a fresh dir: a genesis-only chain created by a separately started candidate node
NODES["alt2"] = (51480, 51481)
start_node("alt2", CAND)
stop_node("alt2")
rc, out = run([H + "/replay-mainnet.sh"] + common + ["--peer", "127.0.0.1:%d" % NODES["ref"][0], "--data-dir", T + "/alt2"])
log("phase_a3.txt", "NEGATIVE non-empty data dir not created by the script (testnet layout): rc=%d %s" % (rc, summary(out)))
exp = T + "/chain.raw"
rc, out = run([H + "/replay-mainnet.sh"] + common + ["--data-dir", T + "/cand-import2", "--import", exp])
log("phase_a3.txt", "NEGATIVE import without --fixed-difficulty (chain was mined at difficulty 1): rc=%d %s" % (rc, summary(out)))
rc, out = run([H + "/replay-mainnet.sh"] + common + ["--data-dir", T + "/cand-import3", "--import", exp,
               "--import-arg", "--fixed-difficulty", "--import-arg", "1", "--issuance-ref"])
open(EV + "/phase_a3_harness_import.txt", "w").write(out + "\n")
log("phase_a3.txt", "HARNESS RUN (verified import route, v0.18 export -> candidate import): rc=%d\n  " % rc + "\n  ".join(summary(out)))
stop_node("ref")
