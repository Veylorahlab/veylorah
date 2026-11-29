"""Helpers for the mainnet-candidate private-testnet runs. All nodes bind 127.0.0.1; P2P only between local
nodes (--add-exclusive-node); --fixed-difficulty 1 (testnet only)."""
import json, os, subprocess, time, urllib.request

# Override with the environment for a new run (MC_CAND, MC_REFBIN, MC_T, MC_EV); defaults = the first run.
CAND = os.environ.get("MC_CAND", "/build/veylorah/build/mainnet-candidate/bin")
REFBIN = os.environ.get("MC_REFBIN", "/tmp/privfix/core-static/build/release-static/bin")     # v0.18.5.4 + miner privacy (mainnet H=10000)
T = os.environ.get("MC_T", "/build/forge/mc-run")
EV = os.environ.get("MC_EV", "/build/veylorah/contrib/veylorah/mainnet-candidate/evidence")
NODES = {"ref": (51080, 51081), "cand": (51180, 51181), "node2": (51280, 51281), "alt": (51380, 51381)}
WALLET = {"ref": 51090, "cand": 51190}

def post(url, payload, timeout=3600):
    return json.loads(urllib.request.urlopen(urllib.request.Request(url, json.dumps(payload).encode(),
        {"Content-Type": "application/json"}), timeout=timeout).read())
def jr(port, m, p=None, timeout=3600):
    r = post("http://127.0.0.1:%d/json_rpc" % port, {"jsonrpc": "2.0", "id": "0", "method": m, "params": p or {}}, timeout)
    if "error" in r: raise RuntimeError("%s: %s" % (m, r["error"]))
    return r["result"]
def jtry(port, m, p=None):
    return post("http://127.0.0.1:%d/json_rpc" % port, {"jsonrpc": "2.0", "id": "0", "method": m, "params": p or {}})
def other(port, path, p=None): return post("http://127.0.0.1:%d/%s" % (port, path), p or {})
def log(name, text):
    os.makedirs(EV, exist_ok=True)
    open(os.path.join(EV, name), "a").write(text.rstrip() + "\n"); print(text, flush=True)
def rpcp(n): return NODES[n][1]
def height(n): return jr(rpcp(n), "get_info")["height"]
def info(n): return jr(rpcp(n), "get_info")

def start_node(n, binary, offline=True, peers=(), extra=()):
    d = "%s/%s" % (T, n); os.makedirs(d, exist_ok=True)
    args = [binary + "/veylorahd", "--testnet", "--non-interactive", "--data-dir", d, "--log-file", d + "/veylorahd.log",
            "--p2p-bind-ip", "127.0.0.1", "--p2p-bind-port", str(NODES[n][0]), "--rpc-bind-ip", "127.0.0.1",
            "--rpc-bind-port", str(NODES[n][1]), "--no-zmq", "--no-igd", "--hide-my-port", "--disable-dns-checkpoints",
            "--fixed-difficulty", "1", "--detach", "--pidfile", d + ".pid"] + (["--offline"] if offline else []) + list(extra)
    for p in peers: args += ["--add-exclusive-node", "127.0.0.1:%d" % NODES[p][0]]
    if not offline and not peers: args += ["--add-exclusive-node", "127.0.0.1:1"]  # never dial seeds
    subprocess.run(args, capture_output=True)
    for _ in range(180):
        try: info(n); return
        except Exception: time.sleep(1)
    raise RuntimeError("node %s did not start" % n)

def stop_node(n):
    pidf = "%s/%s.pid" % (T, n)
    pid = int(open(pidf).read().strip()) if os.path.exists(pidf) else None
    try: other(rpcp(n), "stop_daemon")
    except Exception: pass
    for _ in range(300):
        if pid is None or not os.path.exists("/proc/%d" % pid): break
        time.sleep(1)
    time.sleep(1)

def start_wallet(who, binary, node):
    d = "%s/wallets-%s" % (T, who); os.makedirs(d, exist_ok=True)
    p = subprocess.Popen([binary + "/veylorah-wallet-rpc", "--testnet", "--daemon-address", "127.0.0.1:%d" % rpcp(node),
        "--trusted-daemon", "--rpc-bind-ip", "127.0.0.1", "--rpc-bind-port", str(WALLET[who]), "--disable-rpc-login",
        "--wallet-dir", d, "--log-file", d + "/wallet-rpc.log", "--log-level", "1", "--non-interactive"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    for _ in range(90):
        try: jr(WALLET[who], "get_version"); return p
        except Exception: time.sleep(1)
    raise RuntimeError("wallet rpc %s did not start" % who)

def stop_wallet(who, p):
    try: jr(WALLET[who], "close_wallet")
    except Exception: pass
    try: jtry(WALLET[who], "stop_wallet")
    except Exception: pass
    try: p.wait(60)
    except Exception: p.kill()

def w(who, m, p=None, timeout=7200): return jr(WALLET[who], m, p, timeout)
def openw(who, name):
    try: w(who, "close_wallet")
    except Exception: pass
    w(who, "open_wallet", {"filename": name, "password": ""}); w(who, "refresh")
def mkwallet(who, name):
    try: w(who, "close_wallet")
    except Exception: pass
    if not os.path.exists("%s/wallets-%s/%s" % (T, who, name)):
        w(who, "create_wallet", {"filename": name, "password": "", "language": "English"})
    else:
        w(who, "open_wallet", {"filename": name, "password": ""})
    a = w(who, "get_address")["address"]; w(who, "close_wallet"); return a

def mine_to(n, target, addr):
    port = rpcp(n)
    if target - height(n) > 30:
        other(port, "start_mining", {"miner_address": addr, "threads_count": 1, "do_background_mining": False, "ignore_battery": True})
        while height(n) < target - 25: time.sleep(0.5)
        other(port, "stop_mining"); time.sleep(2)
    while height(n) < target:
        t = jr(port, "get_block_template", {"wallet_address": addr, "reserve_size": 8})
        r = jtry(port, "submit_block", [t["blocktemplate_blob"]])
        if "error" in r: raise RuntimeError("submit_block %r" % r)
    return height(n)

def tx_json(n, txid):
    return json.loads(other(rpcp(n), "get_transactions", {"txs_hashes": [txid], "decode_as_json": True})["txs"][0]["as_json"])
