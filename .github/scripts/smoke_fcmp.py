#!/usr/bin/env python3
"""Local smoke test of a packaged Veylorah build on a private, offline test network.

Starts veylorahd on its test network (offline, loopback only, fixed difficulty 1), mines past the
FCMP++ activation heights (v17 at 2100, v18 at 2120 on the test network), then drives
veylorah-wallet-rpc: create two wallets, send a transfer, confirm it and check the balances.
Nothing here touches the public network or any real funds.

usage: smoke_fcmp.py --bin DIR
"""
import argparse, json, os, shutil, socket, subprocess, sys, tempfile, time, urllib.request

EXE = ".exe" if sys.platform == "win32" else ""
ATOMIC = 10 ** 12
OPENER = urllib.request.build_opener(urllib.request.ProxyHandler({}))


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def post(url, payload, timeout=600):
    req = urllib.request.Request(url, json.dumps(payload).encode(), {"Content-Type": "application/json"})
    return json.load(OPENER.open(req, timeout=timeout))


def rpc(port, method, params=None, timeout=600):
    r = post("http://127.0.0.1:%d/json_rpc" % port, {"jsonrpc": "2.0", "id": "0", "method": method, "params": params or {}}, timeout)
    if "error" in r:
        raise RuntimeError("%s: %s" % (method, r["error"]))
    return r["result"]


def wait_for(fn, seconds, what):
    end = time.time() + seconds
    last = None
    while time.time() < end:
        try:
            v = fn()
            if v:
                return v
        except Exception as e:  # not up yet
            last = e
        time.sleep(1)
    raise RuntimeError("timed out waiting for %s (%s)" % (what, last))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bin", required=True)
    ap.add_argument("--mine-to", type=int, default=2200)
    a = ap.parse_args()
    b = os.path.abspath(a.bin)
    root = tempfile.mkdtemp(prefix="veylorah-smoke-")
    dport, p2p, wport = free_port(), free_port(), free_port()
    procs = []
    ok = False
    try:
        d = os.path.join(root, "node")
        node = subprocess.Popen([os.path.join(b, "veylorahd" + EXE), "--testnet", "--offline", "--non-interactive",
            "--data-dir", d, "--log-file", os.path.join(root, "veylorahd.log"), "--p2p-bind-ip", "127.0.0.1",
            "--p2p-bind-port", str(p2p), "--rpc-bind-ip", "127.0.0.1", "--rpc-bind-port", str(dport),
            "--no-zmq", "--no-igd", "--disable-dns-checkpoints", "--fixed-difficulty", "1"],
            stdout=open(os.path.join(root, "node.out"), "wb"), stderr=subprocess.STDOUT)
        procs.append(node)
        wait_for(lambda: rpc(dport, "get_info", timeout=10), 180, "daemon RPC")
        print("daemon up; nettype", rpc(dport, "get_info")["nettype"], flush=True)

        wd = os.path.join(root, "wallets")
        os.makedirs(wd)
        wal = subprocess.Popen([os.path.join(b, "veylorah-wallet-rpc" + EXE), "--testnet", "--daemon-address",
            "127.0.0.1:%d" % dport, "--trusted-daemon", "--rpc-bind-ip", "127.0.0.1", "--rpc-bind-port", str(wport),
            "--disable-rpc-login", "--wallet-dir", wd, "--log-file", os.path.join(root, "wallet-rpc.log"),
            "--non-interactive"], stdout=open(os.path.join(root, "wallet.out"), "wb"), stderr=subprocess.STDOUT)
        procs.append(wal)
        wait_for(lambda: rpc(wport, "get_version", timeout=10), 120, "wallet RPC")

        def w(m, p=None, timeout=1800):
            return rpc(wport, m, p, timeout)

        w("create_wallet", {"filename": "recipient", "password": "", "language": "English"})
        recip = w("get_address")["address"]
        w("close_wallet")
        w("create_wallet", {"filename": "miner", "password": "", "language": "English"})
        miner = w("get_address")["address"]
        print("wallets created", flush=True)

        def height():
            return rpc(dport, "get_info")["height"]

        def mine_to(target):
            while height() < target:
                t = rpc(dport, "get_block_template", {"wallet_address": miner, "reserve_size": 8})
                r = post("http://127.0.0.1:%d/json_rpc" % dport,
                         {"jsonrpc": "2.0", "id": "0", "method": "submit_block", "params": [t["blocktemplate_blob"]]})
                if "error" in r:
                    raise RuntimeError("submit_block: %r" % (r["error"],))

        t0 = time.time()
        mine_to(2090)
        v = rpc(dport, "hard_fork_info")["version"]
        print("height %d, fork version %d (before v17)" % (height(), v), flush=True)
        assert v < 17, "expected a pre-v17 fork version at height 2090"
        mine_to(a.mine_to)
        v = rpc(dport, "hard_fork_info")["version"]
        print("height %d, fork version %d, %.0fs" % (height(), v, time.time() - t0), flush=True)
        assert v >= 18, "expected fork version 18 (FCMP++ only) at height %d" % a.mine_to

        w("refresh")
        bal = w("get_balance")
        print("miner balance %.6f, unlocked %.6f" % (bal["balance"] / ATOMIC, bal["unlocked_balance"] / ATOMIC), flush=True)
        assert bal["unlocked_balance"] > 0, "miner has no unlocked funds"
        amount = min(1 * ATOMIC, bal["unlocked_balance"] // 4)
        tx = w("transfer", {"destinations": [{"address": recip, "amount": amount}], "get_tx_key": True})
        print("transfer sent: tx %s fee %d" % (tx["tx_hash"], tx["fee"]), flush=True)
        assert tx["tx_hash"]
        mine_to(height() + 15)
        w("refresh")
        w("close_wallet")
        w("open_wallet", {"filename": "recipient", "password": ""})
        w("refresh")
        rb = w("get_balance")
        print("recipient balance %d (expected %d), unlocked %d" % (rb["balance"], amount, rb["unlocked_balance"]), flush=True)
        assert rb["balance"] == amount and rb["unlocked_balance"] == amount, "recipient balance mismatch"
        ok = True
    finally:
        for p in procs:
            p.terminate()
        for p in procs:
            try:
                p.wait(60)
            except Exception:
                p.kill()
        if not ok:
            for f in ("veylorahd.log", "wallet-rpc.log", "node.out", "wallet.out"):
                fp = os.path.join(root, f)
                if os.path.exists(fp):
                    print("---- tail of", f)
                    print("".join(open(fp, errors="replace").readlines()[-40:]))
        shutil.rmtree(root, ignore_errors=True)
    print("SMOKE RESULT: %s" % ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
