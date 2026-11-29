"""Final validation suite on the PUBLIC-TESTNET build (H=60, v17=120, v18=140).
All nodes bind 127.0.0.1; P2P only between local nodes via --add-exclusive-node."""
import json, os, subprocess, sys, time, urllib.request, shutil
BIN = "/build/veylorah/build/pubtest-portable/bin"
T = "/build/vtest4"; EV = T + "/evidence"
N = {1: (49080, 49081), 2: (49180, 49181), 3: (49280, 49281)}
WP = 49090
def post(url, payload, timeout=3600):
    return json.loads(urllib.request.urlopen(urllib.request.Request(url, json.dumps(payload).encode(), {"Content-Type": "application/json"}), timeout=timeout).read())
def jr(port, m, p=None, timeout=3600):
    r = post("http://127.0.0.1:%d/json_rpc" % port, {"jsonrpc": "2.0", "id": "0", "method": m, "params": p or {}}, timeout)
    if "error" in r: raise RuntimeError("%s: %s" % (m, r["error"]))
    return r["result"]
def jtry(port, m, p=None):
    return post("http://127.0.0.1:%d/json_rpc" % port, {"jsonrpc": "2.0", "id": "0", "method": m, "params": p or {}})
def other(port, path, p=None): return post("http://127.0.0.1:%d/%s" % (port, path), p or {})
def w(m, p=None, timeout=7200): return jr(WP, m, p, timeout)
def log(name, text):
    open(os.path.join(EV, name), "a").write(text.rstrip() + "\n"); print(text, flush=True)
def height(n): return jr(N[n][1], "get_info")["height"]
def info(n): return jr(N[n][1], "get_info")
def start_node(n, offline=True, peers=(), extra=()):
    d = "%s/node%d" % (T, n); os.makedirs(d, exist_ok=True)
    args = [BIN + "/veylorahd", "--testnet", "--non-interactive", "--data-dir", d, "--log-file", d + "/veylorahd.log",
            "--p2p-bind-ip", "127.0.0.1", "--p2p-bind-port", str(N[n][0]), "--rpc-bind-ip", "127.0.0.1",
            "--rpc-bind-port", str(N[n][1]), "--no-zmq", "--no-igd", "--disable-dns-checkpoints", "--fixed-difficulty", "1",
            "--detach", "--pidfile", d + ".pid"] + (["--offline"] if offline else []) + list(extra)
    for p in peers: args += ["--add-exclusive-node", "127.0.0.1:%d" % N[p][0]]
    subprocess.run(args, capture_output=True)
    for _ in range(120):
        try: info(n); return
        except Exception: time.sleep(1)
    raise RuntimeError("node %d did not start" % n)
def stop_node(n):
    pidf = "%s/node%d.pid" % (T, n)
    pid = int(open(pidf).read().strip()) if os.path.exists(pidf) else None
    try: other(N[n][1], "stop_daemon")
    except Exception: pass
    for _ in range(300):
        if pid is None or not os.path.exists("/proc/%d" % pid): break
        time.sleep(1)
    time.sleep(1)
def start_wallet():
    d = T + "/wallets"; os.makedirs(d, exist_ok=True)
    p = subprocess.Popen([BIN + "/veylorah-wallet-rpc", "--testnet", "--daemon-address", "127.0.0.1:%d" % N[1][1], "--trusted-daemon",
        "--rpc-bind-ip", "127.0.0.1", "--rpc-bind-port", str(WP), "--disable-rpc-login", "--wallet-dir", d,
        "--log-file", d + "/wallet-rpc.log", "--log-level", "1", "--non-interactive"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    for _ in range(60):
        try: w("get_version"); return p
        except Exception: time.sleep(1)
    raise RuntimeError("wallet rpc did not start")
def stop_wallet(p):
    try: w("close_wallet")
    except Exception: pass
    try: other(WP, "json_rpc", {"jsonrpc": "2.0", "id": "0", "method": "stop_wallet"})
    except Exception: pass
    try: p.wait(60)
    except Exception: p.kill()
def openw(name):
    try: w("close_wallet")
    except Exception: pass
    w("open_wallet", {"filename": name, "password": ""}); w("refresh")
def mine_to(n, target, addr):
    port = N[n][1]
    if target - height(n) > 30:
        other(port, "start_mining", {"miner_address": addr, "threads_count": 1, "do_background_mining": False, "ignore_battery": True})
        while height(n) < target - 25: time.sleep(0.3)
        other(port, "stop_mining"); time.sleep(2)
    while height(n) < target:
        t = jr(port, "get_block_template", {"wallet_address": addr, "reserve_size": 8})
        r = jtry(port, "submit_block", [t["blocktemplate_blob"]])
        if "error" in r: raise RuntimeError("submit_block %r" % r)
    return height(n)
def tool(*a):
    p = subprocess.run([BIN + "/veylorah_coinbase_tool"] + list(a), capture_output=True, text=True)
    return p.returncode, p.stdout.strip(), p.stderr.strip()
def remote_conns():
    """Any TCP connection from this machine to a non-loopback peer on testnet ports (must be none)."""
    out = []
    for f in ("/proc/net/tcp", "/proc/net/tcp6"):
        if not os.path.exists(f): continue
        for line in open(f).read().splitlines()[1:]:
            rem = line.split()[2]; ip, port = rem.split(":"); port = int(port, 16)
            if port in (48080, 49080, 49180, 49280) and ip not in ("0100007F", "00000000000000000000000001000000", "00000000", "00000000000000000000000000000000"):
                out.append(rem)
    return out
