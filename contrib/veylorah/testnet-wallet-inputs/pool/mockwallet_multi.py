"""Mock wallet RPC (127.0.0.1) for the TWO PAYMENTS pool check: transfer_split pays one batch
in TWO transactions. Modes:
  ok2      reply with two tx hashes (amount_list split 60/40)
  lost     both parts sent, but the reply has no tx_hash_list; get_transfers then shows the two parts
  partial  part 1 relayed, then an error; get_transfers shows part 1 only
Every request is logged. Usage: mockwallet_multi.py PORT LOG MODE"""
import json, sys, time, http.server, socketserver
PORT, LOG, MODE = int(sys.argv[1]), sys.argv[2], sys.argv[3]
H1, H2 = "a1" * 32, "b2" * 32
state = {"sent": None}
def logj(o): open(LOG, "a").write(json.dumps(o) + "\n")
class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_POST(self):
        m = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        meth = m.get("method"); res = {"id": m.get("id"), "jsonrpc": "2.0"}
        if meth == "transfer_split":
            d = m["params"]["destinations"]; amt = sum(x["amount"] for x in d)
            p1 = amt * 6 // 10; p2 = amt - p1
            state["sent"] = (d[0]["address"], p1, p2, int(time.time()))
            logj({"t": time.time(), "method": meth, "destinations": d, "mode": MODE})
            if MODE == "ok2":
                res["result"] = {"tx_hash_list": [H1, H2], "amount_list": [p1, p2], "fee_list": [11, 12]}
            elif MODE == "lost":
                # the wallet sent both parts but the reply carries no tx_hash_list (lost/garbled reply)
                res["result"] = {}
            else:
                res["error"] = {"code": -4, "message": "transaction 2/2 was not relayed (part 1 " + H1 + " was)"}
        elif meth == "get_transfers":
            out = []
            if state["sent"]:
                a, p1, p2, ts = state["sent"]
                out.append({"txid": H1, "timestamp": ts, "amount": p1, "destinations": [{"address": a, "amount": p1}]})
                if MODE != "partial":
                    out.append({"txid": H2, "timestamp": ts, "amount": p2, "destinations": [{"address": a, "amount": p2}]})
            res["result"] = {"out": out, "pending": []}
            logj({"t": time.time(), "method": meth, "returned": [o["txid"][:8] for o in out]})
        else:
            res["result"] = {}
        b = json.dumps(res).encode()
        try:
            self.send_response(200); self.send_header("Content-Type", "application/json"); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)
        except Exception: pass
class S(socketserver.ThreadingMixIn, http.server.HTTPServer): daemon_threads = True
S(("127.0.0.1", PORT), H).serve_forever()
