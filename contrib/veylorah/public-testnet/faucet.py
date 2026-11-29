#!/usr/bin/env python3
"""Owner-run test-coin faucet for the PUBLIC FCMP++ TESTNET (disposable coins).

Set up once with `sudo bash faucet-setup.sh`, start the faucet wallet RPC as
printed there (127.0.0.1:48083, random digest login written by the wallet RPC to
/var/lib/veylorah-testnet/veylorah-wallet-rpc.48083.login, mode 0600), then as user veytest:
  faucet.py send <testnet address> [amount]     # default 2, max 10 test coins
  faucet.py balance
No password is ever passed on a command line. Every payout is appended to faucet.log.
"""
import hashlib, http.client, json, os, sys, time
HOST, PORT, PATH = "127.0.0.1", 48083, "/json_rpc"; MAX = 10.0; ATOMIC = 10**12
LOGIN = "/var/lib/veylorah-testnet/veylorah-wallet-rpc.48083.login"
if not os.path.exists(LOGIN):  # package built before the rename
    LOGIN = "/var/lib/veylorah-testnet/monero-wallet-rpc.48083.login"  # VEYLORAH-COMPAT: login file of older packages
_user, _pw = open(LOGIN).read().strip().split(":", 1)

def _digest_header(challenge, method, uri):
    """RFC 2617 digest, algorithm MD5, qop=auth. The wallet RPC offers MD5 and MD5-sess and binds the
    nonce to the connection, so the challenge is answered on the same keep-alive connection (urllib's
    digest handler answers MD5-sess on a new connection and always gets 401)."""
    f = {}
    for part in challenge.split(" ", 1)[1].split(","):
        k, _, v = part.strip().partition("="); f[k] = v.strip('"')
    h = lambda x: hashlib.md5(x.encode()).hexdigest()
    cnonce, nc = os.urandom(8).hex(), "00000001"
    ha1 = h("%s:%s:%s" % (_user, f["realm"], _pw)); ha2 = h("%s:%s" % (method, uri))
    resp = h("%s:%s:%s:%s:auth:%s" % (ha1, f["nonce"], nc, cnonce, ha2))
    return ('Digest username="%s", realm="%s", nonce="%s", uri="%s", algorithm=MD5, qop=auth, nc=%s, '
            'cnonce="%s", response="%s"' % (_user, f["realm"], f["nonce"], uri, nc, cnonce, resp))

def rpc(m, p=None):
    data = json.dumps({"jsonrpc": "2.0", "id": "0", "method": m, "params": p or {}}).encode()
    hdr = {"Content-Type": "application/json"}
    c = http.client.HTTPConnection(HOST, PORT, timeout=600)
    try:
        c.request("POST", PATH, data, hdr); r1 = c.getresponse(); raw = r1.read()
        if r1.status == 401:
            ch = [x for x in r1.headers.get_all("WWW-Authenticate") or [] if "algorithm=MD5," in x.replace(" ", "") + ","]
            if not ch: raise SystemExit("wallet RPC offers no MD5 digest challenge")
            hdr["Authorization"] = _digest_header(ch[0], "POST", PATH)
            c.request("POST", PATH, data, hdr); r1 = c.getresponse(); raw = r1.read()
        if r1.status != 200: raise SystemExit("wallet RPC HTTP %d" % r1.status)
    finally:
        c.close()
    r = json.loads(raw)
    if "error" in r: raise SystemExit("wallet error: %s" % r["error"])
    return r["result"]

if len(sys.argv) < 2: raise SystemExit(__doc__)
if sys.argv[1] == "balance":
    b = rpc("get_balance"); print("balance %.6f unlocked %.6f" % (b["balance"] / ATOMIC, b["unlocked_balance"] / ATOMIC)); sys.exit(0)
if sys.argv[1] == "send":
    addr = sys.argv[2]; amt = float(sys.argv[3]) if len(sys.argv) > 3 else 2.0
    if not (0 < amt <= MAX): raise SystemExit("amount must be in (0, %g]" % MAX)
    if not rpc("validate_address", {"address": addr, "any_net_type": True}).get("nettype") == "testnet":
        raise SystemExit("not a testnet address")
    r = rpc("transfer", {"destinations": [{"address": addr, "amount": int(amt * ATOMIC)}]})
    line = "%s sent %.6f to %s tx %s fee %d" % (time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()), amt, addr, r["tx_hash"], r["fee"])
    open("/var/lib/veylorah-testnet/faucet.log", "a").write(line + "\n"); print(line); sys.exit(0)
raise SystemExit(__doc__)
