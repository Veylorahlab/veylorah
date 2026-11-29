#!/usr/bin/env python3
"""Additional end-to-end checks on the same private testnet (run after msig_e2e.py):
  - 3-of-5 multisig wallet created AFTER the fork (v18): several signer subsets and orders,
    five-message flow, submitted by a co-signer
  - 2-of-3 (pre-fork wallet M3) with the co-signer as submitter
  - wallet-cli sign_multisig / submit_multisig on the FCMP++ tx set (M3)
Usage: msig_e2e_extra.py
"""
import os, subprocess, sys
import msig_e2e as t

F = ["F1", "F2", "F3", "F4", "F5"]
# one process per signer: the multisig-enable flag is only persisted once kex rewrites the keys file
for n, p in zip(F, ["p1", "p2", "p3", "p4", "p5"]):
    t.PROC[n] = p
RES = {"pass": [], "fail": []}

def ok(name, cond, detail=""):
    (RES["pass"] if cond else RES["fail"]).append(name)
    t.log(("PASS " if cond else "FAIL ") + name + (" :: " + detail if detail else ""))

def confirmed(txid):
    inpool, bh, ver, rct, nin = t.tx_info(txid)
    return (not inpool) and bool(bh) and rct == 7, "tx %s height %s rct_type %s inputs %d" % (txid, bh, rct, nin)

def flow_3of5(names, order, submitter):
    """P transfer -> Q1 commit -> Q2 commit+share -> Q1 share -> P complete; `submitter` relays."""
    P, Q1, Q2 = order
    t.sync(names)
    m = t.w(P, "transfer", {"destinations": [{"address": t.S["addr"]["miner"], "amount": t.ATOMIC // 5}],
                            "do_not_relay": True})["multisig_txset"]
    t.w(Q1, "describe_transfer", {"multisig_txset": m})
    r = t.w(Q1, "sign_multisig", {"tx_data_hex": m}); assert not r.get("tx_hash_list"); m = r["tx_data_hex"]
    r = t.w(Q2, "sign_multisig", {"tx_data_hex": m}); assert not r.get("tx_hash_list"); m = r["tx_data_hex"]
    r = t.w(Q1, "sign_multisig", {"tx_data_hex": m}); assert not r.get("tx_hash_list"); m = r["tx_data_hex"]
    r = t.w(P, "sign_multisig", {"tx_data_hex": m}); assert r.get("tx_hash_list"); m = r["tx_data_hex"]
    return t.w(submitter, "submit_multisig", {"tx_data_hex": m})["tx_hash_list"]

def cli(wallet, *command, stdin="\ny\n"):  # blank line = wallet password re-prompt, y = confirmation
    args = [t.BIN + "/veylorah-wallet-cli", "--testnet", "--wallet-file", os.path.join(t.ROOT, "wallets", wallet),
            "--password", "", "--daemon-address", "127.0.0.1:%d" % t.DPORT, "--trusted-daemon",
            "--log-file", os.path.join(t.ROOT, "wallets", "cli.log"), "--command"] + list(command)
    p = subprocess.run(args, input=stdin, capture_output=True, text=True, timeout=1200,
                       env=dict(os.environ))
    return p.returncode, p.stdout + p.stderr

def close(name):
    p = t.PROC[name]
    try:
        t.jrpc("http://127.0.0.1:%d" % t.WPORTS[p], "close_wallet")
    except Exception:
        pass
    t.CUR.pop(p, None)

def main():
    t.start_daemon(); t.start_wallets()
    h = t.height()
    assert h > t.V18, "must run after the fork"
    only_cli = "cli" in sys.argv[1:]
    # ---- 3-of-5 created after the fork
    if only_cli:
        pass
    elif "F" not in t.S["addr"]:
        t.S["addr"]["F"] = t.make_msig(F, 3)
        t.save_state(t.S)
    if not only_cli:
      t.log("3-of-5 F created at height %d (after v18): %s" % (t.height(), t.S["addr"]["F"][:16]))
      t.refresh("miner")
    for _ in ([] if only_cli else range(4)):
        t.w("miner", "transfer", {"destinations": [{"address": t.S["addr"]["F"], "amount": 2 * t.ATOMIC}]})
        t.mine(1)
    t.mine(11)
    for order, sub in [] if only_cli else [(("F1", "F2", "F3"), "F2"), (("F3", "F5", "F1"), "F1"), (("F5", "F4", "F2"), "F4"), (("F2", "F4", "F5"), "F5")]:
        name = "3-of-5 post-fork wallet, proposer %s, co-signers %s,%s, submitted by co-signer %s" % (order[0], order[1], order[2], sub)
        try:
            txids = flow_3of5(F, order, sub)
            t.mine(1)
            c, d = confirmed(txids[0])
            ok(name, c, d)
        except Exception as e:
            ok(name, False, str(e)[:300])
        t.mine(10)
    if not only_cli:
        bals = {n: t.bal(n)[0] for n in F}
        ok("3-of-5 all five signers agree on balance", len(set(bals.values())) == 1, str(bals))

    # ---- 2-of-3 with the co-signer submitting
    M3 = ["A", "B", "C"]
    t.refresh("miner")
    t.w("miner", "transfer", {"destinations": [{"address": t.S["addr"]["M3"], "amount": 3 * t.ATOMIC}]})
    t.mine(12)
    try:
        if only_cli: raise StopIteration
        t.sync(M3)
        m1 = t.w("A", "transfer", {"destinations": [{"address": t.S["addr"]["miner"], "amount": t.ATOMIC // 3}], "do_not_relay": True})["multisig_txset"]
        m2 = t.w("C", "sign_multisig", {"tx_data_hex": m1})["tx_data_hex"]
        m3 = t.w("A", "sign_multisig", {"tx_data_hex": m2})["tx_data_hex"]
        txids = t.w("C", "submit_multisig", {"tx_data_hex": m3})["tx_hash_list"]
        t.mine(1)
        c, d = confirmed(txids[0])
        ok("2-of-3 pre-fork wallet, proposer A, co-signer C submits", c, d)
    except StopIteration:
        pass
    except Exception as e:
        ok("2-of-3 pre-fork wallet, proposer A, co-signer C submits", False, str(e)[:300])
    t.mine(11)

    # ---- wallet-cli sign / submit (proposal via RPC, then cli for every later step)
    try:
        t.sync(M3)
        m1 = t.w("B", "transfer", {"destinations": [{"address": t.S["addr"]["miner"], "amount": t.ATOMIC // 3}], "do_not_relay": True})["multisig_txset"]
        f = os.path.join(t.ROOT, "cli_msig_tx")
        open(f, "wb").write(bytes.fromhex(m1))
        for n in ("A", "B"):
            close(n)
        rc1, o1 = cli("A", "sign_multisig", f)
        t.log("cli A sign_multisig rc=%d: %s" % (rc1, " | ".join(l for l in o1.splitlines() if "successfully" in l or "Error" in l)[:300]))
        rc2, o2 = cli("B", "sign_multisig", f)
        t.log("cli B sign_multisig rc=%d: %s" % (rc2, " | ".join(l for l in o2.splitlines() if "successfully" in l or "complete" in l or "Error" in l)[:300]))
        rc3, o3 = cli("A", "submit_multisig", f)
        txid = None
        for l in o3.splitlines():
            if "Transaction successfully submitted" in l or "transaction <" in l.lower():
                t.log("cli A submit_multisig: " + l.strip()[:200])
        import re
        m = re.search(r"<([0-9a-f]{64})>", o3)
        txid = m.group(1) if m else None
        t.mine(1)
        if txid:
            c, d = confirmed(txid)
        else:
            c, d = False, "no txid in cli output: " + o3[-400:]
        ok("wallet-cli sign_multisig x2 + submit_multisig (FCMP++ set, 2-of-3 pre-fork wallet)", c, d)
    except Exception as e:
        ok("wallet-cli sign_multisig x2 + submit_multisig (FCMP++ set, 2-of-3 pre-fork wallet)", False, str(e)[:300])
    t.mine(11)
    t.log("EXTRA SUMMARY: %d passed, %d failed: %s" % (len(RES["pass"]), len(RES["fail"]), RES["fail"]))

if __name__ == "__main__":
    main()
