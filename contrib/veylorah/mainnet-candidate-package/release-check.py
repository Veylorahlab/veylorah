#!/usr/bin/env python3
"""CANDIDATE — FCMP++ NOT ACTIVE ON MAINNET; heights set at testnet sign-off; do not announce.

Verification of the Veylorah FCMP++ mainnet candidate binaries (read-only; touches no live node or data).

usage: release-check.py --bin DIR [--manifest tools/launch-manifest.json] [--no-offline-start]
                        [--rpc-port 58281] [--p2p-port 58280]

1. Production identity gate: DIR/veylorah_release_check --production <values from the frozen
   launch manifest>. Requires "PASS: PRODUCTION identity and funding verification", the mainnet
   genesis a1046e79...ad9f, miner-privacy height 10000 and the v17/v18 PLACEHOLDER line.
2. Offline mainnet start (throw-away data dir under /tmp, 127.0.0.1 ports only, --offline):
   genesis block hash, height 1, v17/v18 earliest heights 400000000 / 400000720 (unreachable),
   current fork version below 17; then --fixed-difficulty must be refused on mainnet.
Prints RESULT: PASS or RESULT: FAIL.
"""
import argparse, json, os, shutil, socket, subprocess, sys, tempfile, time, urllib.request

GENESIS = "a1046e796bf5dc06dbc64ec4b22f93808bceca1666a6df30ad033b367ae7ad9f"
FAILS = []

def check(ok, what):
    print("  [%s] %s" % ("PASS" if ok else "FAIL", what), flush=True)
    if not ok:
        FAILS.append(what)

def port_free(p):
    s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        s.bind(("127.0.0.1", p)); return True
    except OSError:
        return False
    finally:
        s.close()

def rpc(port, method, params=None):
    req = urllib.request.Request("http://127.0.0.1:%d/json_rpc" % port,
        json.dumps({"jsonrpc": "2.0", "id": "0", "method": method, "params": params or {}}).encode(),
        {"Content-Type": "application/json"})
    return json.load(urllib.request.urlopen(req, timeout=30))["result"]

def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin", required=True)
    ap.add_argument("--manifest", default=os.path.join(here, "launch-manifest.json"))
    ap.add_argument("--no-offline-start", action="store_true")
    ap.add_argument("--rpc-port", type=int, default=58281)
    ap.add_argument("--p2p-port", type=int, default=58280)
    a = ap.parse_args()
    b = os.path.abspath(a.bin)
    m = json.load(open(a.manifest))
    args = ["--production", m["genesis_hash"], m["manifest_sha256"], m["network_id"],
            *m["inputs"]["funding_addresses"], *m["inputs"]["seed_nodes"]]

    print("== 1. veylorah_release_check --production (frozen launch manifest)")
    p = subprocess.run([os.path.join(b, "veylorah_release_check"), *args], capture_output=True, text=True, timeout=300)
    out = p.stdout + p.stderr
    print("\n".join("    " + l for l in out.strip().splitlines()))
    check(p.returncode == 0 and "PASS: PRODUCTION identity and funding verification" in out, "production identity and funding verification")
    check(("Genesis: " + GENESIS) in out, "mainnet genesis " + GENESIS[:8] + "..." + GENESIS[-4:])
    check("Miner privacy activation height (mainnet): 10000" in out, "miner-privacy height 10000 (as the H=10000 release)")
    check("(mainnet): 400000000 / 400000720  (PLACEHOLDER, not activated)" in out, "mainnet v17/v18 are the guarded placeholders (FCMP++ not active)")

    if not a.no_offline_start:
        print("== 2. offline mainnet start (throw-away data dir, 127.0.0.1:%d/%d, --offline)" % (a.rpc_port, a.p2p_port))
        if not (port_free(a.rpc_port) and port_free(a.p2p_port)):
            check(False, "ports %d/%d free (choose others with --rpc-port/--p2p-port)" % (a.rpc_port, a.p2p_port))
        else:
            d = tempfile.mkdtemp(prefix="veylorah-candidate-check-")
            cmd = [os.path.join(b, "veylorahd"), "--offline", "--non-interactive", "--data-dir", d,
                   "--p2p-bind-ip", "127.0.0.1", "--p2p-bind-port", str(a.p2p_port),
                   "--rpc-bind-ip", "127.0.0.1", "--rpc-bind-port", str(a.rpc_port),
                   "--no-zmq", "--no-igd", "--disable-dns-checkpoints", "--log-file", os.path.join(d, "veylorahd.log")]
            node = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            try:
                info = None
                for _ in range(180):
                    try:
                        info = rpc(a.rpc_port, "get_info"); break
                    except Exception:
                        if node.poll() is not None: break
                        time.sleep(1)
                check(info is not None, "offline mainnet node answers RPC")
                if info:
                    g = rpc(a.rpc_port, "get_block_header_by_height", {"height": 0})["block_header"]["hash"]
                    print("    nettype %s, height %d, genesis %s" % (info.get("nettype"), info["height"], g))
                    check(info.get("nettype") == "mainnet", "nettype mainnet")
                    check(g == GENESIS, "genesis block hash")
                    check(info["height"] == 1, "height 1 (genesis only)")
                    h17 = rpc(a.rpc_port, "hard_fork_info", {"version": 17}); h18 = rpc(a.rpc_port, "hard_fork_info", {"version": 18})
                    cur = rpc(a.rpc_port, "hard_fork_info")
                    print("    hard_fork_info: current version %d; v17 earliest height %d; v18 earliest height %d"
                          % (cur["version"], h17["earliest_height"], h18["earliest_height"]))
                    check(cur["version"] < 17, "current fork version below 17")
                    check(h17["earliest_height"] == 400000000 and h18["earliest_height"] == 400000720,
                          "v17/v18 earliest heights 400000000 / 400000720 (no v17 reachable)")
            finally:
                node.terminate()
                try: node.wait(120)
                except Exception: node.kill()
                shutil.rmtree(d, ignore_errors=True)
            d = tempfile.mkdtemp(prefix="veylorah-candidate-check-")
            r = subprocess.run(cmd[:1] + ["--offline", "--non-interactive", "--data-dir", d, "--fixed-difficulty", "1",
                   "--p2p-bind-ip", "127.0.0.1", "--p2p-bind-port", str(a.p2p_port), "--rpc-bind-ip", "127.0.0.1",
                   "--rpc-bind-port", str(a.rpc_port), "--no-zmq", "--no-igd", "--log-file", os.path.join(d, "l.log")],
                   capture_output=True, text=True, timeout=180)
            shutil.rmtree(d, ignore_errors=True)
            check(r.returncode != 0, "--fixed-difficulty refused on mainnet (exit %d)" % r.returncode)
    print("RESULT: %s" % ("PASS" if not FAILS else "FAIL (%d)" % len(FAILS)))
    return 0 if not FAILS else 1

if __name__ == "__main__":
    sys.exit(main())
