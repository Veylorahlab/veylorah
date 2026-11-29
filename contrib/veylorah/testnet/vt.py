"""Veylorah private-testnet helpers (127.0.0.1 only)."""
import json, time, urllib.request, subprocess, os, sys

DAEMON = "http://127.0.0.1:48081"
WALLET = "http://127.0.0.1:48090"
EVID = os.environ.get("VT_EVID", "/build/vtest/evidence")
os.makedirs(EVID, exist_ok=True)

def _post(url, payload, timeout=600):
    req = urllib.request.Request(url, data=json.dumps(payload).encode(), headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return json.loads(r.read().decode())

def rpc(method, params=None, url=None, timeout=600):
    url = url or DAEMON
    r = _post(url + "/json_rpc", {"jsonrpc": "2.0", "id": "0", "method": method, "params": params or {}}, timeout)
    if "error" in r:
        raise RuntimeError("%s: %s" % (method, r["error"]))
    return r["result"]

def rpc_try(method, params=None, url=None):
    url = url or DAEMON
    r = _post(url + "/json_rpc", {"jsonrpc": "2.0", "id": "0", "method": method, "params": params or {}})
    return r

def other(path, params=None, url=None):
    url = url or DAEMON
    return _post(url + "/" + path, params or {})

def wrpc(method, params=None, timeout=1800):
    return rpc(method, params, url=WALLET, timeout=timeout)

def height():
    return rpc("get_info")["height"]

def log(name, text, mode="a"):
    with open(os.path.join(EVID, name), mode) as f:
        f.write(text if text.endswith("\n") else text + "\n")
    print(text, flush=True)

def submit_template_block(address):
    """Add one block from the daemon's own template (fixed difficulty 1: any nonce is valid PoW)."""
    t = rpc("get_block_template", {"wallet_address": address, "reserve_size": 8})
    r = rpc_try("submit_block", [t["blocktemplate_blob"]])
    if "error" in r:
        raise RuntimeError("submit_block failed: %r" % r["error"])
    return t

def mine_to(target, address, threads=1, poll=0.2, exact=True):
    """Built-in miner for the bulk, then single template blocks to land exactly on target."""
    h = height()
    if h >= target:
        return h
    if target - h > 40:
        _builtin_mine_to(target - 40, address, threads, poll)
    while height() < target:
        submit_template_block(address)
    return height()

def _builtin_mine_to(target, address, threads=1, poll=0.2):
    """Mine with the daemon's built-in miner until chain height >= target."""
    h = height()
    if h >= target:
        return h
    r = other("start_mining", {"miner_address": address, "threads_count": threads,
                               "do_background_mining": False, "ignore_battery": True})
    if r.get("status") != "OK":
        raise RuntimeError("start_mining: %r" % r)
    try:
        while True:
            h = height()
            if h >= target:
                break
            time.sleep(poll)
    finally:
        other("stop_mining")
    time.sleep(1)
    return height()

def open_wallet(name):
    try:
        wrpc("close_wallet")
    except Exception:
        pass
    wrpc("open_wallet", {"filename": name, "password": ""})

def tool(*args):
    exe = "/build/veylorah/build/release/bin/veylorah_coinbase_tool"
    p = subprocess.run([exe] + list(args), capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr
