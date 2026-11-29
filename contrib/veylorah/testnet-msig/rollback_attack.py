#!/usr/bin/env python3
"""Backup-restore (rollback) attack on the FCMP++ multisig proposer, private testnet only.

Attack: the proposer P persists its FROST nonce seed at `transfer`. If P later restores a wallet
backup taken after `transfer`, the seed is back. A malicious co-signer Q re-signs the *same*
proposal with a fresh commitment; if P aggregates again it publishes a second signature under the
same nonce commitment with a different binding factor / challenge. Each such pair is one more
linear equation in P's nonce pair and key share (three suffice to solve for the key share).

Scenarios (all with P=A, Q=B, wallet M3; S3 only exercises the daemon check):
  S1  tx1 completed but not broadcast, P restores backup, Q re-signs  -> must be refused
  S2  tx1 broadcast (in pool), P restores backup and also loses the wallet-side journal -> refused
  S3  as S2, and the per-user journal is lost too -> refused by the daemon spent/pool check
Evidence: wallet log lines "FCMP++ multisig: aggregated input ... own_commitment=... sal_proof=..."
(two different sal_proof values with the same own_commitment = nonce reuse).
Usage: rollback_attack.py <label>
"""
import os, re, shutil, sys, time
import msig_e2e as t

LABEL = sys.argv[1] if len(sys.argv) > 1 else "run"
WD = os.path.join(t.ROOT, "wallets")
BK = os.path.join(t.ROOT, "backup-" + LABEL)
LOGF = os.path.join(WD, "rpc-p1.log")  # A's process

def close(name):
    p = t.PROC[name]
    try:
        t.jrpc("http://127.0.0.1:%d" % t.WPORTS[p], "close_wallet")
    except Exception:
        pass
    t.CUR.pop(p, None)

def backup(name):
    close(name)
    os.makedirs(BK, exist_ok=True)
    for f in (name, name + ".keys"):
        shutil.copy2(os.path.join(WD, f), os.path.join(BK, f))

def restore(name):
    close(name)
    for f in (name, name + ".keys"):
        shutil.copy2(os.path.join(BK, f), os.path.join(WD, f))

def fingerprints(since):
    out = []
    with open(LOGF, errors="replace") as f:
        f.seek(since)
        for line in f:
            m = re.search(r"aggregated input <?(\w+)>? own_commitment=<?(\w+)>? sal_proof=<?(\w+)>?", line)
            if m:
                out.append(m.groups())
    return out

def fund():
    t.refresh("miner")
    t.w("miner", "transfer", {"destinations": [{"address": t.S["addr"]["M3"], "amount": 2 * t.ATOMIC}]})
    t.mine(12)

def scenario(name, broadcast_first, drop_wallet_journal, drop_user_journal=False):
    M3 = ["A", "B", "C"]
    fund()
    t.sync(M3)
    m1 = t.w("A", "transfer", {"destinations": [{"address": t.S["addr"]["miner"], "amount": t.ATOMIC // 4}],
                               "do_not_relay": True})["multisig_txset"]
    backup("A")                                   # backup taken while the payout is open
    pos = os.path.getsize(LOGF)
    m2 = t.w("B", "sign_multisig", {"tx_data_hex": m1})["tx_data_hex"]
    r3 = t.w("A", "sign_multisig", {"tx_data_hex": m2})
    t.log("%s %s: first aggregation txid %s" % (LABEL, name, r3["tx_hash_list"]))
    if broadcast_first:
        t.w("A", "submit_multisig", {"tx_data_hex": r3["tx_data_hex"]})
        t.log("%s %s: tx1 broadcast (in pool, not mined)" % (LABEL, name))
    restore("A")                                  # P restores the backup: nonce seed is back
    if drop_wallet_journal:
        j = os.path.join(WD, "A.fcmp-msig-journal")
        if os.path.exists(j):
            os.remove(j)
            t.log("%s %s: wallet-side journal removed (simulates restoring the whole wallet directory)" % (LABEL, name))
    if drop_user_journal:
        d = os.environ["VEYLORAH_FCMP_MSIG_JOURNAL_DIR"]
        if os.path.isdir(d):
            shutil.rmtree(d)
            t.log("%s %s: per-user journal removed as well (worst case: both journals lost)" % (LABEL, name))
    m2b = t.w("B", "sign_multisig", {"tx_data_hex": m1})["tx_data_hex"]   # malicious re-sign, fresh commitment
    ok, r = t.w_try("A", "sign_multisig", {"tx_data_hex": m2b})
    fps = fingerprints(pos)
    t.log("%s %s: second aggregation after restore: %s" % (LABEL, name, ("SUCCEEDED " + str(r.get("tx_hash_list"))) if ok else ("REFUSED: " + r[:220])))
    for fp in fps:
        t.log("%s %s: fingerprint input=%s own_commitment=%s sal_proof=%s" % (LABEL, name, fp[0][:16], fp[1][:16], fp[2][:16]))
    reused = len(fps) >= 2 and fps[0][1] == fps[1][1] and fps[0][2] != fps[1][2]
    t.log("%s %s: RESULT %s" % (LABEL, name, "NONCE REUSED (two different SA/L proofs under one commitment): key share leak"
                                   if reused else "no nonce reuse"))
    # clean up: make sure nothing remains in the pool for the next scenario
    t.mine(12)
    return reused

if __name__ == "__main__":
    t.start_daemon(); t.start_wallets()
    which = sys.argv[2:] or ["S1", "S2", "S3"]
    if "S1" in which:
        scenario("S1", broadcast_first=False, drop_wallet_journal=False)
    if "S2" in which:
        scenario("S2", broadcast_first=True, drop_wallet_journal=True)
    if "S3" in which:
        scenario("S3", broadcast_first=True, drop_wallet_journal=True, drop_user_journal=True)
