"""Minimal stratum stub (127.0.0.1): gives XMRig ONE fixed job and records the
first submits. Usage: stubpool.py PORT HASHING_BLOB SEED_HASH ALGO HEIGHT OUT"""
import socket, json, sys, time
port, blob, seed, algo, height, out = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4], int(sys.argv[5]), sys.argv[6]
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(("127.0.0.1", int(port))); s.listen(1)
c, _ = s.accept(); f = c.makefile("rwb")
got = 0
job = {"blob": blob, "job_id": "a" * 32, "target": "ffffff7f", "height": height, "seed_hash": seed, "algo": algo}
while got < int(__import__("os").environ.get("NSUB", "3")):
    line = f.readline()
    if not line: break
    m = json.loads(line)
    if m.get("method") == "login":
        f.write((json.dumps({"id": m["id"], "jsonrpc": "2.0", "error": None, "result": {"id": "b" * 32, "job": job, "status": "OK"}}) + "\n").encode()); f.flush()
    elif m.get("method") == "submit":
        open(out, "a").write(json.dumps(m["params"]) + "\n"); got += 1
        f.write((json.dumps({"id": m["id"], "jsonrpc": "2.0", "error": None, "result": {"status": "OK"}}) + "\n").encode()); f.flush()
c.close()
