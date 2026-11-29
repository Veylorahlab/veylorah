"""Phase A2: local test of contrib/veylorah/mainnet-replay/replay-mainnet.sh against the short private chain
from phase A1 (reference = v0.18 + miner privacy binary; candidate = this build), in testnet mode.
Expect: P2P sync v0.18 -> candidate, IDENTICAL [0,tip), ISSUANCE MODEL MATCHES on both nodes, RESULT: PASS.
Negative controls: a data dir in use and a data dir holding a foreign chain are refused; a different
chain is reported DIFFERENT."""
import sys, os, subprocess
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mc import *
H = "/build/veylorah/contrib/veylorah/mainnet-replay"
def run(args):
    p = subprocess.run(args, capture_output=True, text=True); return p.returncode, (p.stdout + p.stderr).strip()
def summary(out): return [l for l in out.splitlines() if l.startswith(("FAIL", "RESULT", "IDENTICAL", "DIFFERENT", "ISSUANCE", "range", "model", "daemon", "coinbase"))]

start_node("ref", REFBIN, offline=False)  # no outbound peers; accepts the candidate's connection
wp = start_wallet("ref", REFBIN, "ref"); openw("ref", "A"); A = w("ref", "get_address")["address"]; stop_wallet("ref", wp)
log("phase_a2.txt", "reference node up: height %d top %s" % (height("ref"), info("ref")["top_block_hash"]))
common = ["--bin", CAND, "--ref-rpc", "127.0.0.1:%d" % rpcp("ref"), "--nettype", "testnet",
          "--p2p-port", str(NODES["cand"][0]), "--rpc-port", str(NODES["cand"][1]),
          "--daemon-arg", "--fixed-difficulty", "--daemon-arg", "1", "--stall-min", "10", "--timeout-min", "60"]
peer = ["--peer", "127.0.0.1:%d" % NODES["ref"][0]]

# negative 1: the data dir of a running node
rc, out = run([H + "/replay-mainnet.sh"] + common + peer + ["--data-dir", T + "/ref"])
log("phase_a2.txt", "NEGATIVE data dir in use by the reference: rc=%d %s" % (rc, summary(out)))

# negative 2: a dir holding a chain the script did not create (a separate chain mined by the candidate)
start_node("alt", CAND); mine_to("alt", 40, A)
log("phase_a2.txt", "alt chain (candidate, separate) height %d top %s" % (height("alt"), info("alt")["top_block_hash"]))
# negative 3: compare the reference with that different chain
rc, out = run(["python3", H + "/replay_compare.py", "127.0.0.1:%d" % rpcp("ref"), "127.0.0.1:%d" % rpcp("alt")])
log("phase_a2.txt", "NEGATIVE compare reference vs separate chain: rc=%d %s" % (rc, summary(out)))
stop_node("alt")
rc, out = run([H + "/replay-mainnet.sh"] + common + peer + ["--data-dir", T + "/alt"])
log("phase_a2.txt", "NEGATIVE data dir holds a foreign chain: rc=%d %s" % (rc, summary(out)))

# positive: full harness run, P2P sync from the v0.18 reference, issuance on both nodes
rc, out = run([H + "/replay-mainnet.sh"] + common + peer + ["--data-dir", T + "/cand", "--issuance-ref"])
open(EV + "/phase_a2_harness_run.txt", "w").write(out + "\n")
log("phase_a2.txt", "HARNESS RUN (P2P route): rc=%d\n  " % rc + "\n  ".join(summary(out)))

# offline route: export with the reference tools, import with verification into a new dir
exp = T + "/chain.raw"
stop_node("ref")
rc1, out1 = run([REFBIN + "/monero-blockchain-export", "--testnet", "--data-dir", T + "/ref", "--output-file", exp])  # VEYLORAH-COMPAT: binary name of the deployed v0.18 reference build
log("phase_a2.txt", "reference export rc=%d size %s" % (rc1, os.path.getsize(exp) if os.path.exists(exp) else None))
start_node("ref", REFBIN, offline=False)
rc, out = run([H + "/replay-mainnet.sh"] + common + ["--data-dir", T + "/cand-import", "--import", exp])
open(EV + "/phase_a2_harness_import.txt", "w").write(out + "\n")
log("phase_a2.txt", "HARNESS RUN (verified import route): rc=%d\n  " % rc + "\n  ".join(summary(out)))
stop_node("ref")
