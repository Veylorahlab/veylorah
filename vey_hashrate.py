#!/usr/bin/env python3
"""Veylorah network hashrate monitor.

Every run (started by the systemd timer) it:
  1. reads the network difficulty and the last blocks from the local node RPC,
  2. reads the public stats of each configured pool,
  3. works out each pool's share of the network hashrate (and of the recent
     blocks, where a pool publishes its found blocks), plus "unknown / solo",
  4. writes hashrate.json for the website page /hashrate.html,
  5. raises an alert (log file, journal, optional Telegram) when one pool or the
     largest identified miner goes over the share limit, or when the chain
     reorganises deeper than the configured number of blocks.

Python 3 standard library only.

  vey_hashrate.py                  one run with /etc/vey-hashrate/config.json
  vey_hashrate.py --config FILE    one run with another config file
  vey_hashrate.py --probe URL      look for the stats API of a pool web site
  vey_hashrate.py --test-alert     send a test message through the alert path
"""
import argparse
import datetime as _dt
import json
import os
import re
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

VERSION = "1.0.0"
DEFAULT_CONFIG = "/etc/vey-hashrate/config.json"
USER_AGENT = "vey-hashrate/" + VERSION

DEFAULTS = {
    "node_rpc": "http://127.0.0.1:58081",      # VEY mainnet RPC default port
    "node_rpc_user": "",
    "node_rpc_password": "",
    "block_target_seconds": 120,
    "window_blocks": 720,                       # ~24 hours at 2-minute blocks
    "reorg_track_blocks": 200,
    "reorg_alert_depth": 3,                     # alert when a reorg replaces >= this many blocks
    "share_alert_percent": 40.0,
    "alert_cooldown_minutes": 360,
    "output_json": "/home/administrator/veylorah/Veylorah-Mainnet-Candidate/website/hashrate.json",
    "state_file": "/var/lib/vey-hashrate/state.json",
    "alert_log": "/var/log/vey-hashrate/alerts.log",
    "telegram_file": "/etc/vey-hashrate/telegram.json",
    "http_timeout_seconds": 15,
    "history_points": 576,                      # 48 hours of 5-minute samples
    "pools": [],
}

# Paths tried by --probe and by pools with "type": "auto".
PROBE_PATHS = [
    "/api/stats",                 # cryptonote-nodejs-pool family
    "/api/pool/stats",            # nodejs-pool family
    "/api/live_stats",
    "/api/poolstats",
    "/api/pool",
    "/api/v1/stats",
    "/api/v1/pool/stats",
    "/api/network/stats",
    "/stats",
    "/pool/stats",                # p2pool data-api
    "/local/stratum",             # p2pool data-api
    "/api/stats_solo",
    "/api/stats_prop",
    "/api/solo/stats",
    "/api/prop/stats",
]

HASHRATE_KEYS = ("hashrate", "hashRate", "hash_rate", "poolHashrate", "pool_hashrate",
                 "hashrate_15m", "hashrate_1h", "hashrate_current", "currentHashrate")


# --------------------------------------------------------------------------- helpers

def now_utc():
    return _dt.datetime.now(_dt.timezone.utc)


def iso(ts=None):
    d = now_utc() if ts is None else _dt.datetime.fromtimestamp(ts, _dt.timezone.utc)
    return d.strftime("%Y-%m-%dT%H:%M:%SZ")


def log(msg):
    print(f"{iso()} {msg}", flush=True)


def http_get_json(url, timeout, data=None, user="", password=""):
    headers = {"User-Agent": USER_AGENT, "Accept": "application/json"}
    body = None
    if data is not None:
        body = json.dumps(data).encode()
        headers["Content-Type"] = "application/json"
    req = urllib.request.Request(url, data=body, headers=headers)
    handlers = []
    if user:
        mgr = urllib.request.HTTPPasswordMgrWithDefaultRealm()
        mgr.add_password(None, url, user, password)
        handlers.append(urllib.request.HTTPDigestAuthHandler(mgr))
    opener = urllib.request.build_opener(*handlers)
    with opener.open(req, timeout=timeout) as r:
        raw = r.read(8 * 1024 * 1024)
    return json.loads(raw.decode("utf-8", "replace"))


def atomic_write(path, text, mode=0o644):
    d = os.path.dirname(path) or "."
    os.makedirs(d, exist_ok=True)
    tmp = f"{path}.tmp-{os.getpid()}"
    with open(tmp, "w", encoding="utf-8") as f:
        f.write(text)
    os.chmod(tmp, mode)
    os.replace(tmp, path)


def dig(obj, path):
    """Read a dotted path such as "pool.hashrate" or "pool_statistics.hashRate"."""
    cur = obj
    for part in path.split("."):
        if isinstance(cur, dict) and part in cur:
            cur = cur[part]
        elif isinstance(cur, list) and part.isdigit() and int(part) < len(cur):
            cur = cur[int(part)]
        else:
            return None
    return cur


def as_number(v):
    if isinstance(v, bool):
        return None
    if isinstance(v, (int, float)):
        return float(v)
    if isinstance(v, str):
        s = v.strip().replace(",", "")
        m = re.fullmatch(r"([0-9]*\.?[0-9]+)\s*([kKmMgGtT]?)(?:H/s|h/s|H|h)?", s)
        if m:
            mult = {"": 1, "k": 1e3, "m": 1e6, "g": 1e9, "t": 1e12}[m.group(2).lower()]
            return float(m.group(1)) * mult
    return None


def find_hashrate(obj, depth=0):
    """Search a stats document for a pool hashrate value (first match, shallow first)."""
    if depth > 4:
        return None, None
    if isinstance(obj, dict):
        for k in HASHRATE_KEYS:
            if k in obj:
                n = as_number(obj[k])
                if n is not None and n >= 0:
                    return n, k
        for key in ("pool", "pool_statistics", "poolStats", "stats", "data", "result"):
            if isinstance(obj.get(key), dict):
                n, p = find_hashrate(obj[key], depth + 1)
                if n is not None:
                    return n, f"{key}.{p}"
        for k, v in obj.items():
            if isinstance(v, dict):
                n, p = find_hashrate(v, depth + 1)
                if n is not None:
                    return n, f"{k}.{p}"
    return None, None


def find_miners(obj):
    for path in ("pool.miners", "pool_statistics.miners", "miners", "pool.workers",
                 "workers", "connections", "pool_statistics.minersCount", "miners_count"):
        v = dig(obj, path)
        if isinstance(v, (int, float)) and not isinstance(v, bool):
            return int(v)
    return None


# --------------------------------------------------------------------------- node

class Node:
    def __init__(self, cfg):
        self.base = cfg["node_rpc"].rstrip("/")
        self.user = cfg.get("node_rpc_user", "")
        self.password = cfg.get("node_rpc_password", "")
        self.timeout = cfg["http_timeout_seconds"]

    def call(self, method, params=None):
        req = {"jsonrpc": "2.0", "id": "0", "method": method}
        if params is not None:
            req["params"] = params
        r = http_get_json(self.base + "/json_rpc", self.timeout, req, self.user, self.password)
        if "error" in r:
            raise RuntimeError(f"{method}: {r['error']}")
        return r["result"]

    def info(self):
        return self.call("get_info")

    def headers(self, start, end):
        out = []
        step = 100
        h = start
        while h <= end:
            e = min(end, h + step - 1)
            r = self.call("get_block_headers_range", {"start_height": h, "end_height": e})
            out.extend(r.get("headers", []))
            h = e + 1
        return out


# --------------------------------------------------------------------------- pools

def pool_base(p):
    return p["url"].rstrip("/")


def read_pool(p, state, timeout):
    """Return a dict with the pool's hashrate (H/s), miners and recent block heights."""
    res = {"name": p["name"], "url": p.get("site", p["url"]), "ok": False,
           "hashrate": None, "miners": None, "blocks": [], "error": None, "source": None}
    if not p.get("enabled", True):
        res["error"] = "disabled"
        return res
    base = pool_base(p)
    cache = state.setdefault("pool_endpoints", {})
    endpoints = []
    if p.get("stats_url"):
        endpoints.append((p["stats_url"], p.get("hashrate_path")))
    elif p.get("type", "auto") == "auto":
        if cache.get(p["name"]):
            endpoints.append((cache[p["name"]], None))
        endpoints += [(base + path, None) for path in PROBE_PATHS if base + path != cache.get(p["name"])]
    extra_urls = p.get("extra_stats_urls", [])  # summed, e.g. separate SOLO and PROP stats
    total = None
    for url, hpath in endpoints:
        try:
            doc = http_get_json(url, timeout)
        except Exception as e:  # noqa: BLE001 - try the next path
            res["error"] = f"{url}: {e.__class__.__name__}"
            continue
        if hpath:
            n = as_number(dig(doc, hpath))
            used = hpath
        else:
            n, used = find_hashrate(doc)
        if n is None:
            res["error"] = f"{url}: no hashrate field"
            continue
        total = n
        res["source"] = f"{url} [{used}]"
        res["miners"] = find_miners(doc)
        res["blocks"] = extract_blocks(doc)
        if p.get("type", "auto") == "auto" and not p.get("stats_url"):
            cache[p["name"]] = url
        break
    if total is None:
        return res
    for url in extra_urls:
        try:
            doc = http_get_json(url, timeout)
            n, _ = find_hashrate(doc)
            if n:
                total += n
                res["blocks"] += extract_blocks(doc)
        except Exception as e:  # noqa: BLE001
            log(f"pool {p['name']}: extra stats {url} failed: {e}")
    if p.get("blocks_url"):
        try:
            res["blocks"] += extract_blocks(http_get_json(p["blocks_url"], timeout))
        except Exception as e:  # noqa: BLE001
            log(f"pool {p['name']}: blocks_url failed: {e}")
    res["hashrate"] = total * float(p.get("hashrate_multiplier", 1))
    res["blocks"] = sorted(set(h for h in res["blocks"] if isinstance(h, int) and h > 0))
    res["ok"] = True
    res["error"] = None
    return res


def extract_blocks(doc):
    """Heights of blocks a pool says it found, from the common stats layouts."""
    heights = []
    cands = []
    for path in ("pool.blocks", "blocks", "pool_statistics.blocks", "data.blocks", "found_blocks"):
        v = dig(doc, path)
        if isinstance(v, list):
            cands = v
            break
    for b in cands:
        if isinstance(b, dict):
            for k in ("height", "blockHeight", "block_height"):
                if isinstance(b.get(k), int):
                    heights.append(b[k])
                    break
        elif isinstance(b, str):
            # cryptonote-nodejs-pool: "hash:timestamp:..." with the height as the
            # following list item, or "height:hash:..." in some forks.
            parts = b.split(":")
            for part in parts[:2]:
                if part.isdigit() and len(part) < 10:
                    heights.append(int(part))
                    break
        elif isinstance(b, int) and b < 10**9:
            heights.append(b)
    # cryptonote-nodejs-pool keeps blocks as [entry, height, entry, height, ...]
    if cands and all(isinstance(x, (str, int)) for x in cands) and len(cands) % 2 == 0:
        alt = [x for i, x in enumerate(cands) if i % 2 == 1]
        if alt and all(isinstance(x, int) or (isinstance(x, str) and x.isdigit()) for x in alt):
            heights = [int(x) for x in alt]
    return heights


def probe(url, timeout):
    base = url.rstrip("/")
    print(f"Probing {base} ...")
    found = []
    for path in PROBE_PATHS:
        u = base + path
        try:
            doc = http_get_json(u, timeout)
        except Exception as e:  # noqa: BLE001
            print(f"  {path:24s} -> {e.__class__.__name__}")
            continue
        n, key = find_hashrate(doc)
        keys = ", ".join(list(doc.keys())[:12]) if isinstance(doc, dict) else type(doc).__name__
        print(f"  {path:24s} -> JSON ({keys})" + (f"  hashrate {n:.0f} H/s at '{key}'" if n is not None else ""))
        if n is not None:
            found.append((u, key))
    try:
        req = urllib.request.Request(base + "/", headers={"User-Agent": USER_AGENT})
        html = urllib.request.urlopen(req, timeout=timeout).read(2_000_000).decode("utf-8", "replace")
        scripts = re.findall(r'<script[^>]+src="([^"]+)"', html)
        apis = set(re.findall(r'["\'](/?(?:api|stats)[A-Za-z0-9_/\-.]*)["\']', html))
        for s in scripts[:10]:
            su = urllib.parse.urljoin(base + "/", s)
            try:
                js = urllib.request.urlopen(urllib.request.Request(su, headers={"User-Agent": USER_AGENT}),
                                            timeout=timeout).read(3_000_000).decode("utf-8", "replace")
                apis |= set(re.findall(r'["\'`](/?(?:api|stats)[A-Za-z0-9_/\-.]*)["\'`]', js))
                apis |= set(re.findall(r'["\'`](https?://[^"\'`\s]*(?:api|stats)[^"\'`\s]*)["\'`]', js))
            except Exception:  # noqa: BLE001
                pass
        if apis:
            print("  API-looking paths referenced by the web page and its scripts:")
            for a in sorted(apis)[:40]:
                print("    " + a)
    except Exception as e:  # noqa: BLE001
        print(f"  (could not read the web page: {e.__class__.__name__})")
    if found:
        print("\nUse in config.json, for example:")
        print(json.dumps({"name": "POOL NAME", "url": base, "stats_url": found[0][0],
                          "hashrate_path": found[0][1]}, indent=2))
    else:
        print("\nNo stats endpoint with a hashrate was found. Add the pool with \"stats_url\" and"
              " \"hashrate_path\" once you know them (ask the pool operator).")


# --------------------------------------------------------------------------- alerts

class Alerts:
    def __init__(self, cfg, state):
        self.cfg = cfg
        self.state = state.setdefault("alerts", {})
        self.tg = self._load_telegram()

    def _load_telegram(self):
        paths = []
        cred = os.environ.get("CREDENTIALS_DIRECTORY")
        if cred:
            paths.append(os.path.join(cred, "telegram"))
        paths.append(self.cfg["telegram_file"])
        for p in paths:
            try:
                with open(p, encoding="utf-8") as f:
                    d = json.load(f)
                if d.get("bot_token") and d.get("chat_id"):
                    return d
                return None
            except (FileNotFoundError, PermissionError):
                continue
            except Exception as e:  # noqa: BLE001
                log(f"telegram config {p} unreadable: {e}")
                return None
        return None

    def _write_log(self, line):
        try:
            os.makedirs(os.path.dirname(self.cfg["alert_log"]), exist_ok=True)
            with open(self.cfg["alert_log"], "a", encoding="utf-8") as f:
                f.write(line + "\n")
        except Exception as e:  # noqa: BLE001
            log(f"could not write alert log: {e}")

    def _telegram(self, text):
        if not self.tg:
            return
        url = f"https://api.telegram.org/bot{self.tg['bot_token']}/sendMessage"
        data = urllib.parse.urlencode({"chat_id": self.tg["chat_id"], "text": text,
                                       "disable_web_page_preview": "true"}).encode()
        try:
            req = urllib.request.Request(url, data=data, headers={"User-Agent": USER_AGENT})
            urllib.request.urlopen(req, timeout=self.cfg["http_timeout_seconds"]).read()
        except Exception as e:  # noqa: BLE001 - never print the token
            log(f"telegram send failed: {e.__class__.__name__}")

    def send(self, key, text, force=False):
        """Send once per condition; repeat after the cooldown while it lasts."""
        t = time.time()
        last = self.state.get(key, {}).get("sent", 0)
        cooldown = self.cfg["alert_cooldown_minutes"] * 60
        active = self.state.get(key, {}).get("active", False)
        self.state[key] = {"active": True, "sent": last}
        if not force and active and t - last < cooldown:
            return False
        self.state[key]["sent"] = t
        log(f"ALERT {key}: {text}")
        self._write_log(f"{iso()} ALERT {key}: {text}")
        self._telegram(f"VEY monitor: {text}")
        return True

    def clear(self, key, text=None):
        if self.state.get(key, {}).get("active"):
            self.state[key]["active"] = False
            if text:
                log(f"CLEARED {key}: {text}")
                self._write_log(f"{iso()} CLEARED {key}: {text}")
                self._telegram(f"VEY monitor: {text}")


# --------------------------------------------------------------------------- reorgs

def check_reorg(headers, state, alerts, depth_limit, keep):
    """Compare the hashes of recent heights with the last run; return the reorg depth."""
    seen = {int(k): v for k, v in state.get("recent_hashes", {}).items()}
    cur = {h["height"]: h["hash"] for h in headers}
    changed = sorted(h for h in cur if h in seen and seen[h] != cur[h])
    depth = 0
    if changed:
        fork = changed[0]
        old_top = max(seen)
        depth = old_top - fork + 1
        msg = (f"chain reorganisation of {depth} block(s): blocks from height {fork} were replaced "
               f"(old tip {old_top}, new tip {max(cur)}).")
        rec = state.setdefault("reorgs", [])
        rec.append({"time": iso(), "fork_height": fork, "depth": depth})
        del rec[:-50]
        if depth >= depth_limit:
            alerts.send(f"reorg-{fork}-{cur[fork][:12]}", msg, force=True)
        else:
            log("note: " + msg)
    seen.update(cur)
    top = max(seen) if seen else 0
    state["recent_hashes"] = {str(h): v for h, v in seen.items() if h > top - keep}
    return depth


# --------------------------------------------------------------------------- main run

def run(cfg):
    state = {}
    try:
        with open(cfg["state_file"], encoding="utf-8") as f:
            state = json.load(f)
    except FileNotFoundError:
        pass
    except Exception as e:  # noqa: BLE001
        log(f"state file unreadable, starting fresh: {e}")
    alerts = Alerts(cfg, state)
    node = Node(cfg)

    try:
        info = node.info()
    except Exception as e:  # noqa: BLE001
        alerts.send("node-down", f"the local node RPC at {cfg['node_rpc']} is not answering ({e.__class__.__name__}).")
        save_state(cfg, state)
        return 2
    alerts.clear("node-down", "the local node RPC is answering again.")

    height = int(info["height"])          # chain length; the top block is height - 1
    top = height - 1
    target = int(info.get("target") or cfg["block_target_seconds"])
    difficulty = int(info.get("wide_difficulty", "0x0"), 16) if isinstance(info.get("wide_difficulty"), str) \
        else int(info.get("difficulty", 0))
    if not difficulty:
        difficulty = int(info.get("difficulty", 0))
    net_hashrate = difficulty / target if target else 0.0

    window = max(10, int(cfg["window_blocks"]))
    track = max(window, int(cfg["reorg_track_blocks"]))
    start = max(1, top - track + 1)
    headers = node.headers(start, top)
    headers.sort(key=lambda h: h["height"])
    check_reorg(headers, state, alerts, int(cfg["reorg_alert_depth"]), int(cfg["reorg_track_blocks"]))

    win = [h for h in headers if h["height"] > top - window]
    avg_hashrate = 0.0
    if len(win) >= 2:
        span = max(1, win[-1]["timestamp"] - win[0]["timestamp"])
        avg_hashrate = sum(int(h.get("difficulty", 0)) for h in win[1:]) / span
    window_heights = {h["height"] for h in win}

    pools = []
    for p in cfg["pools"]:
        r = read_pool(p, state, cfg["http_timeout_seconds"])
        r["blocks_in_window"] = len([b for b in r["blocks"] if b in window_heights])
        r["blocks_known"] = bool(r["blocks"])
        del r["blocks"]
        pools.append(r)

    limit = float(cfg["share_alert_percent"])
    known_hr = 0.0
    for r in pools:
        if r["ok"] and net_hashrate > 0:
            r["share_percent"] = round(100.0 * r["hashrate"] / net_hashrate, 2)
            known_hr += r["hashrate"]
        else:
            r["share_percent"] = None
        r["block_share_percent"] = round(100.0 * r["blocks_in_window"] / len(win), 2) if (r["blocks_known"] and win) else None
    unknown_hr = max(0.0, net_hashrate - known_hr)
    unknown_pct = round(100.0 * unknown_hr / net_hashrate, 2) if net_hashrate else None

    # Alerts: any single pool over the limit, by hashrate or by blocks found in the window.
    for r in pools:
        key = "share-" + re.sub(r"[^a-z0-9]+", "-", r["name"].lower())
        over = [x for x in (r["share_percent"], r["block_share_percent"]) if x is not None and x > limit]
        if over:
            alerts.send(key, f"{r['name']} has {max(over):.1f}% of the network "
                        f"(limit {limit:.0f}%). Hashrate share {fmt_pct(r['share_percent'])}, "
                        f"blocks in last {len(win)}: {fmt_pct(r['block_share_percent'])}.")
        else:
            alerts.clear(key, f"{r['name']} is back under {limit:.0f}% of the network.")

    # Largest identified miner: the entity with the biggest share, by either measure.
    largest = None
    for r in pools:
        s = max([x for x in (r["share_percent"], r["block_share_percent"]) if x is not None], default=None)
        if s is not None and (largest is None or s > largest["percent"]):
            largest = {"name": r["name"], "percent": s}

    history = state.setdefault("history", [])
    history.append({"t": int(time.time()), "net": round(net_hashrate, 1),
                    "pools": {r["name"]: (round(r["hashrate"], 1) if r["ok"] else None) for r in pools}})
    del history[:-int(cfg["history_points"])]

    out = {
        "generated": iso(),
        "version": VERSION,
        "height": top,
        "difficulty": difficulty,
        "target_seconds": target,
        "network_hashrate": round(net_hashrate, 1),
        "network_hashrate_window_avg": round(avg_hashrate, 1),
        "window_blocks": len(win),
        "share_alert_percent": limit,
        "pools": pools,
        "unknown": {"hashrate": round(unknown_hr, 1), "share_percent": unknown_pct,
                    "label": "Unknown / solo / other pools"},
        "largest_identified": largest,
        "recent_reorgs": state.get("reorgs", [])[-10:],
        "history": history,
    }
    for r in out["pools"]:
        if r.get("error"):
            log(f"pool {r['name']}: {r['error']}")
        r.pop("error", None)
        r.pop("source", None)
        if r["hashrate"] is not None:
            r["hashrate"] = round(r["hashrate"], 1)
    atomic_write(cfg["output_json"], json.dumps(out, separators=(",", ":")))
    save_state(cfg, state)
    log(f"height {top} net {net_hashrate:.0f} H/s; " +
        "; ".join(f"{r['name']} {fmt_pct(r['share_percent'])}" for r in pools) +
        f"; unknown {fmt_pct(unknown_pct)}")
    return 0


def fmt_pct(x):
    return "n/a" if x is None else f"{x:.1f}%"


def save_state(cfg, state):
    try:
        atomic_write(cfg["state_file"], json.dumps(state), 0o600)
    except Exception as e:  # noqa: BLE001
        log(f"could not save state: {e}")


def load_config(path):
    cfg = dict(DEFAULTS)
    try:
        with open(path, encoding="utf-8") as f:
            cfg.update(json.load(f))
    except FileNotFoundError:
        log(f"no config at {path}; using defaults")
    return cfg


def main():
    ap = argparse.ArgumentParser(description="Veylorah network hashrate monitor")
    ap.add_argument("--config", default=DEFAULT_CONFIG)
    ap.add_argument("--probe", metavar="URL")
    ap.add_argument("--test-alert", action="store_true")
    a = ap.parse_args()
    cfg = load_config(a.config)
    if a.probe:
        probe(a.probe, cfg["http_timeout_seconds"])
        return 0
    if a.test_alert:
        state = {}
        al = Alerts(cfg, state)
        print("Telegram configured:", bool(al.tg))
        al.send("test", "test alert from the hashrate monitor.", force=True)
        return 0
    return run(cfg)


if __name__ == "__main__":
    sys.exit(main())
