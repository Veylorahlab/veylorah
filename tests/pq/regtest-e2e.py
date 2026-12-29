#!/usr/bin/env python3
# Copyright (c) 2026, The Veylorah Project
"""End-to-end check of post-quantum (experimental) payments on a regtest node.

Starts a regression-test daemon (--regtest --regtest-pq) on a fresh chain, mines past the activation height, makes
two deposits with the wallet, submits a payment made by tools/pq-fixtures/generate.py and
checks, step by step: the pool balance and note tree, what the miner is paid, that a second
spend of the same notes is refused in the transaction pool and after the first is mined,
that disconnecting blocks takes payments and deposits back out and mining puts them in
again, that the pool survives a restart, and that a reorganisation onto a longer chain from
a second node leaves the pool equal to that node's.

On the chain it has then, two wallets go the whole way without the lab prover: deposits to
the first wallet's own PQ address, a payment to the second wallet (proven in the wallet,
note encrypted with ML-KEM-768 and X25519), the second wallet finding it, a withdrawal to
a transparent address, the same withdrawal refused a second time and refused without or
with another descriptor, its block disconnected and mined again, and finally the withdrawn
output spent in an ordinary transaction.

Then it starts a mainnet daemon on an empty directory, offline, and checks that before the
mainnet activation height it refuses the payment, a deposit and the withdrawal.

usage: regtest-e2e.py BUILD_DIR SCENARIO.json WORK_DIR

  BUILD_DIR   a build with the targets veylorah_regtest_daemon, daemon and simplewallet
  SCENARIO    the .json written by generate.py (regtest network tag), next to its frames;
              the amounts must suit the chain: deposits of whole coins and a fee above the
              node's minimum for a 49 kB transaction, for example
              --amounts 3000000000000 2000000000000 4000000000000 500000000000 --fee 500000000000
  WORK_DIR    an empty or new directory for the chain, the wallet and the logs

The release daemon refuses --regtest; the regression-test daemon is a test target.
Exit status 0 means every check passed.
"""
import json
import os
import re
import subprocess
import sys
import time
import urllib.request

RPC = 18281
P2P = 18280
MAIN_RPC = 18381
MAIN_P2P = 18380
# The one mainnet activation constant, read from the source it is set in.
MAINNET_PQ_HEIGHT = int(re.search(r"constexpr uint64_t MAINNET_PQ_ACTIVATION_HEIGHT = (\d+);",
                                  open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "src", "pq", "pq_config.h")).read()).group(1))
COIN = 10 ** 12


def post(port, path, data, timeout=600):
    req = urllib.request.Request("http://127.0.0.1:%d%s" % (port, path), json.dumps(data).encode(),
                                 {"Content-Type": "application/json"})
    return json.load(urllib.request.urlopen(req, timeout=timeout))


def rpc(method, params=None, port=RPC):
    r = post(port, "/json_rpc", {"jsonrpc": "2.0", "id": "0", "method": method, "params": params or {}})
    if "error" in r:
        raise RuntimeError("%s: %s" % (method, r["error"]))
    return r["result"]


def wait_up(port):
    for _ in range(120):
        try:
            post(port, "/get_height", {}, timeout=2)
            return
        except Exception:
            time.sleep(0.5)
    raise RuntimeError("daemon on port %d did not come up" % port)


def wait_down(proc):
    proc.wait(timeout=120)


class Checks:
    def __init__(self):
        self.n = 0

    def __call__(self, cond, what):
        self.n += 1
        print("%s %s" % ("ok  " if cond else "FAIL", what), flush=True)
        if not cond:
            raise SystemExit("check failed: " + what)


def main():
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    build, scenario_path, work = (os.path.abspath(a) for a in sys.argv[1:])
    scenario = json.load(open(scenario_path))
    frames = os.path.dirname(scenario_path)
    name = scenario["frames"][0][:-3]
    payment = open(os.path.join(frames, name + ".a8"), "rb").read()
    respend = open(os.path.join(frames, name + "-respend.a8"), "rb").read()
    payment_hex = "0308" + payment.hex()
    respend_hex = "0308" + respend.hex()
    deposits = scenario["deposits"]
    fee = scenario["fee"]
    total = sum(d["amount"] for d in deposits)
    os.makedirs(work, exist_ok=True)
    if os.listdir(work):
        raise SystemExit("WORK_DIR must be empty")
    check = Checks()

    regtest_daemon = os.path.join(build, "tests", "regtest", "veylorah_regtest_daemon")
    daemon = os.path.join(build, "bin", "veylorahd")
    wallet_cli = os.path.join(build, "bin", "veylorah-wallet-cli")
    node_dir = os.path.join(work, "node")
    node_log = os.path.join(work, "node.log")

    def start_node():
        out = open(os.path.join(work, "node.out"), "ab")
        p = subprocess.Popen([regtest_daemon, "--regtest", "--regtest-pq", "--keep-fakechain", "--fixed-difficulty", "1",
                              "--data-dir", node_dir, "--p2p-bind-ip", "127.0.0.1", "--p2p-bind-port", str(P2P),
                              "--rpc-bind-ip", "127.0.0.1", "--rpc-bind-port", str(RPC), "--no-zmq", "--no-igd",
                              "--offline", "--non-interactive", "--disable-dns-checkpoints", "--check-updates",
                              "disabled", "--log-level", "1", "--log-file", node_log], stdout=out, stderr=out)
        wait_up(RPC)
        return p

    def stop_node(p):
        post(RPC, "/stop_daemon", {})
        wait_down(p)

    def wallet(stdin, *command):
        r = subprocess.run([wallet_cli, "--regtest", "--password", "", "--daemon-address", "127.0.0.1:%d" % RPC,
                            "--trusted-daemon", "--daemon-ssl", "disabled", "--log-file", os.path.join(work, "wallet.log")]
                           + list(command),
                           input=stdin.encode(), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=1800)
        return r.stdout.decode(errors="replace")

    wallet_file = os.path.join(work, "wallet")

    def mine(n, prev=None):
        params = {"amount_of_blocks": n, "wallet_address": address}
        if prev:
            params["prev_block"] = prev
        return rpc("generateblocks", params)

    def pq():
        return rpc("get_pq_info")

    def height():
        return post(RPC, "/get_height", {})["height"]

    def block_hash(h):
        return rpc("get_block_header_by_height", {"height": h})["block_header"]["hash"]

    def header(h=None):
        if h is None:
            return rpc("get_last_block_header")["block_header"]
        return rpc("get_block_header_by_height", {"height": h})["block_header"]

    def pool():
        return sorted(post(RPC, "/get_transaction_pool_hashes", {}).get("tx_hashes", []))

    def submit(tx_hex, port=RPC):
        return post(port, "/send_raw_transaction", {"tx_as_hex": tx_hex, "do_not_relay": False})

    def block_txs(h):
        return rpc("get_block", {"height": h}).get("tx_hashes", [])

    node = start_node()
    try:
        info = pq()
        check(info["permitted"] and not info["active"] and info["activation_height"] == 2,
              "regtest: PQ permitted, activation height 2, not yet active at height 1")

        out = wallet("\n", "--generate-new-wallet", wallet_file, "--mnemonic-language", "English", "address")
        address = [l for l in out.splitlines() if "Primary address" in l][-1].split()[1]
        mine(90)
        info = pq()
        check(height() == 91 and header()["major_version"] == 19, "mined to height 90 at fork version 19")
        check(info["active"] and info["blocks"] == 89 and info["balance"] == 0 and info["notes"] == 0,
              "PQ pool active and empty after 89 PQ blocks")
        # What a block pays with no transactions. The subsidy falls by a few 1e-5 coins a
        # block, so over this short chain the last empty block is a close reference.
        empty = header()["reward"]
        wallet_args = ["--wallet-file", wallet_file]
        wallet("\n", *wallet_args, "refresh")

        # --- deposits ---------------------------------------------------------------
        deposit_txids = []
        for i, d in enumerate(deposits):
            before = pq()
            out = wallet("\ny\n", *wallet_args, "pq_deposit", "%d.%012d" % divmod(d["amount"], COIN), d["opening"])
            check("Transaction successfully submitted" in out, "deposit %d built and accepted by the transaction pool" % (i + 1))
            txs = pool()
            check(len(txs) == 1, "deposit %d is the one transaction in the pool" % (i + 1))
            deposit_txids.append(txs[0])
            mine(1)
            h = height() - 1
            hdr = header()
            after = pq()
            check(block_txs(h) == [txs[0]], "deposit %d mined in block %d" % (i + 1, h))
            check(after["balance"] == before["balance"] + d["amount"] and after["notes"] == before["notes"] + 1,
                  "pool balance +%d, one more note" % d["amount"])
            declared = json.loads(post(RPC, "/get_transactions", {"txs_hashes": [txs[0]], "decode_as_json": True})
                                  ["txs"][0]["as_json"])["rct_signatures"]["txnFee"]
            check(declared > d["amount"] and abs(hdr["reward"] - empty - (declared - d["amount"])) < 10 ** 9,
                  "block %d pays its miner the real fee %d, not the deposited amount" % (h, declared - d["amount"]))
            wallet("\n", *wallet_args, "refresh")
        info = pq()
        check(info["root"] == scenario["root_after_deposits"], "note-tree root is the root the payment was proven against")
        check(info["balance"] == total, "pool balance is the sum of the deposits")
        deposit_hex = post(RPC, "/get_transactions", {"txs_hashes": [deposit_txids[0]]})["txs"][0]["as_hex"]
        h_deposits = height() - 1

        # --- payment ----------------------------------------------------------------
        r = submit(payment_hex)
        check(r["status"] == "OK", "PQ payment accepted by the transaction pool")
        payment_txid = pool()[0]
        r = submit(respend_hex)
        check(r["status"] != "OK" and r["double_spend"], "second spend of the same notes refused while the first is in the pool")
        mine(1)
        h_payment = height() - 1
        info = pq()
        check(block_txs(h_payment) == [payment_txid], "PQ payment mined in block %d" % h_payment)
        check(info["balance"] == total - fee and info["notes"] == 4, "pool balance -fee, two more notes")
        check(abs(header()["reward"] - empty - fee) < 10 ** 9, "the miner of block %d is paid the fee" % h_payment)
        tx = post(RPC, "/get_transactions", {"txs_hashes": [payment_txid]})["txs"][0]
        check(tx["as_hex"] == payment_hex and tx["block_height"] == h_payment, "the stored transaction is the submitted blob")
        root_after_payment = info["root"]
        r = submit(respend_hex)
        check(r["status"] != "OK" and r["double_spend"], "second spend refused after the first is mined")
        r = submit(payment_hex)
        check(r["status"] != "OK" or pool() == [], "the mined payment cannot be submitted again")
        out = wallet("\n", *wallet_args, "refresh")
        check("Error" not in out and "error" not in out.lower().replace("no error", ""), "the wallet scans the block holding the PQ payment")

        # The daemon does not build block templates on side branches, so blocks are
        # disconnected with pop_blocks, which runs the same code a reorganisation runs to
        # take blocks off the chain and return their transactions to the pool. A real
        # reorganisation onto a longer chain from a second node follows at the end.
        def pop(n):
            r = post(RPC, "/pop_blocks", {"nblocks": n})
            if r.get("status") != "OK":
                raise RuntimeError("pop_blocks: %s" % r)

        # --- disconnect 1: the payment's block ------------------------------------------
        pop(1)
        info = pq()
        check(height() == h_payment, "block %d disconnected" % h_payment)
        check(info["balance"] == total and info["notes"] == 2 and info["root"] == scenario["root_after_deposits"],
              "the payment is taken back out of the PQ pool")
        check(pool() == [payment_txid], "the payment is back in the transaction pool")
        mine(1)
        info = pq()
        check(block_txs(h_payment) == [payment_txid] and info["balance"] == total - fee and info["root"] == root_after_payment,
              "mined again in block %d, pool state as before" % h_payment)

        # --- restart ------------------------------------------------------------------
        before = pq()
        stop_node(node)
        node = start_node()
        check(pq() == before, "the PQ pool is the same after a restart")

        # --- disconnect 2: the second deposit and the payment ------------------------------
        pop(2)
        info = pq()
        check(height() == h_deposits and info["balance"] == deposits[0]["amount"] and info["notes"] == 1,
              "two blocks disconnected: only the first deposit is left in the PQ pool")
        check(pool() == sorted([payment_txid, deposit_txids[1]]), "the second deposit and the payment are back in the transaction pool")
        mine(1)
        check(block_txs(h_deposits) == [deposit_txids[1]], "block %d takes the deposit; the payment waits for its root" % h_deposits)
        mine(1)
        info = pq()
        check(block_txs(h_payment) == [payment_txid] and info["balance"] == total - fee and info["root"] == root_after_payment,
              "block %d takes the payment, pool state as before" % h_payment)

        # --- double spend the other way round ---------------------------------------------
        pop(1)
        check(pool() == [payment_txid] and pq()["balance"] == total, "payment unmined again")
        rpc("flush_txpool")
        r = submit(respend_hex)
        check(r["status"] == "OK", "with the first spend gone, the second spend of the same notes is accepted")
        respend_txid = pool()[0]
        mine(1)
        check(block_txs(h_payment) == [respend_txid] and pq()["balance"] == total - fee, "and mined in block %d" % h_payment)
        r = submit(payment_hex)
        check(r["status"] != "OK" and r["double_spend"], "now the first spend is the double spend, and is refused")
        mine(3)
        final = pq()
        final_height = height()
        check(final["balance"] == total - fee and final["notes"] == 4, "state before the reorganisation: both deposits and one payment")

        # --- a real reorganisation ----------------------------------------------------------
        # A second node mines a longer chain of its own from the genesis block. When the
        # two connect, the first node must leave its chain for that one: every deposit and
        # payment is disconnected and the PQ pool ends up empty, as on the other node.
        stop_node(node)
        other_dir = os.path.join(work, "node2")
        out2 = open(os.path.join(work, "node2.out"), "ab")
        other_args = [regtest_daemon, "--regtest", "--regtest-pq", "--keep-fakechain", "--fixed-difficulty", "1",
                      "--data-dir", other_dir, "--p2p-bind-ip", "127.0.0.1", "--p2p-bind-port", str(P2P + 10),
                      "--rpc-bind-ip", "127.0.0.1", "--rpc-bind-port", str(RPC + 10), "--no-zmq", "--no-igd",
                      "--non-interactive", "--disable-dns-checkpoints", "--check-updates", "disabled",
                      "--allow-local-ip", "--log-level", "1", "--log-file", os.path.join(work, "node2.log")]
        # offline while it mines its own chain, then restarted so the first node can reach it
        other = subprocess.Popen(other_args + ["--offline"], stdout=out2, stderr=out2)
        try:
            wait_up(RPC + 10)
            rpc("generateblocks", {"amount_of_blocks": final_height + 9, "wallet_address": address}, port=RPC + 10)
            other_height = post(RPC + 10, "/get_height", {})["height"]
            other_top = rpc("get_last_block_header", port=RPC + 10)["block_header"]["hash"]
            check(other_height == final_height + 10, "second node mined its own chain to height %d" % (other_height - 1))
            post(RPC + 10, "/stop_daemon", {})
            wait_down(other)
            other = subprocess.Popen(other_args, stdout=out2, stderr=out2)
            wait_up(RPC + 10)
            out1 = open(os.path.join(work, "node.out"), "ab")
            node = subprocess.Popen([regtest_daemon, "--regtest", "--regtest-pq", "--keep-fakechain", "--fixed-difficulty", "1",
                                     "--data-dir", node_dir, "--p2p-bind-ip", "127.0.0.1", "--p2p-bind-port", str(P2P),
                                     "--rpc-bind-ip", "127.0.0.1", "--rpc-bind-port", str(RPC), "--no-zmq", "--no-igd",
                                     "--non-interactive", "--disable-dns-checkpoints", "--check-updates", "disabled",
                                     "--allow-local-ip", "--add-exclusive-node", "127.0.0.1:%d" % (P2P + 10),
                                     "--log-level", "1", "--log-file", node_log], stdout=out1, stderr=out1)
            wait_up(RPC)
            check(pq() == final, "first node restarted with its own chain and PQ pool")
            for _ in range(240):
                if height() == other_height and header()["hash"] == other_top:
                    break
                time.sleep(0.5)
            check(height() == other_height and header()["hash"] == other_top,
                  "reorganisation: the first node switched to the second node's chain (height %d)" % (other_height - 1))
            info = pq()
            theirs = rpc("get_pq_info", port=RPC + 10)
            check(info["balance"] == 0 and info["notes"] == 0 and info["root"] == theirs["root"] and info["blocks"] == theirs["blocks"],
                  "after the reorganisation the PQ pool is empty and equal to the second node's")
            reorg_height = other_height
            stop_node(node)
            node = start_node()
            check(pq() == info, "and it is the same after a restart")

            # --- two wallets, no lab prover: deposit -> send -> receive -> withdraw ------------
            def money(text):
                whole, _, frac = text.partition(".")
                return int(whole) * COIN + int((frac + "0" * 12)[:12])

            def pq_address(args):
                # the first line of input answers the password prompt when keys are created
                out = wallet("\n\n", *args, "pq_address")
                lines = [l.strip() for l in out.splitlines() if re.fullmatch("[0-9a-f]{2560}", l.strip())]
                if not lines:
                    raise RuntimeError("no PQ address in: " + out[-2000:])
                return lines[-1]

            def pq_balance(args):
                out = wallet("\n", *args, "pq_balance")
                m = re.search(r"Post-quantum balance \(experimental\): ([0-9.]+) in (\d+) unspent notes", out)
                if not m:
                    raise RuntimeError("no PQ balance in: " + out[-2000:])
                return money(m.group(1)), int(m.group(2))

            def balance(args):
                out = wallet("\n", *args, "balance")
                m = re.search(r"Balance: ([0-9.]+), unlocked balance: ([0-9.]+)", out)
                if not m:
                    raise RuntimeError("no balance in: " + out[-2000:])
                return money(m.group(1)), money(m.group(2))

            def sent(out, what):
                m = re.search(what + r" sent: <([0-9a-f]{64})>.*proof built in ([0-9.]+) s", out)
                f = re.search(r"fee ([0-9.]+)\.", out)
                if not m or not f:
                    raise RuntimeError("not sent: " + out[-3000:])
                return m.group(1), money(f.group(1)), float(m.group(2))

            # The transactions of the abandoned chain are still in the transaction pool,
            # where they can never be mined. Clear them so the pool can be compared exactly.
            rpc("flush_txpool")
            check(pool() == [], "transaction pool cleared of the abandoned chain's transactions")
            wallet_b = os.path.join(work, "wallet-b")
            out = wallet("\n", "--generate-new-wallet", wallet_b, "--mnemonic-language", "English", "address")
            address_b = [l for l in out.splitlines() if "Primary address" in l][-1].split()[1]
            b_args = ["--wallet-file", wallet_b]
            wallet("\n", *wallet_args, "refresh")
            pq_a = pq_address(wallet_args)
            pq_b = pq_address(b_args)
            check(pq_a != pq_b and pq_address(wallet_args) == pq_a, "each wallet has its own PQ address, and keeps it")
            check(pq_balance(wallet_args) == (0, 0) and pq_balance(b_args) == (0, 0), "both wallets start with no PQ notes")

            for i, coins in enumerate((5, 2)):
                out = wallet("\ny\n", *wallet_args, "pq_deposit", "%d" % coins)
                check("Transaction successfully submitted" in out, "wallet A: deposit %d of %d to its own PQ address" % (i + 1, coins))
                mine(1)
                wallet("\n", *wallet_args, "refresh")
            info = pq()
            check(info["balance"] == 7 * COIN and info["notes"] == 2, "pool: 7 coins in two notes")
            check(pq_balance(wallet_args) == (7 * COIN, 2), "wallet A finds both deposits: 7 coins in 2 notes")
            check(pq_balance(b_args) == (0, 0), "wallet B sees nothing of them")

            # send: A -> B, 4 coins, proven in the wallet
            out = wallet("\n\n", *wallet_args, "pq_send", pq_b, "4")
            send_txid, send_fee, send_seconds = sent(out, "Payment")
            check(pool() == [send_txid], "wallet A: payment of 4 to wallet B proven (%.0f s) and accepted by the transaction pool" % send_seconds)
            mine(1)
            info = pq()
            check(info["balance"] == 7 * COIN - send_fee and info["notes"] == 4, "pool: minus the fee, two more notes")
            check(pq_balance(b_args) == (4 * COIN, 1), "wallet B decrypts its note, recomputes the commitment and has 4 coins")
            check(pq_balance(wallet_args) == (3 * COIN - send_fee, 2), "wallet A is left with 3 coins minus the fee: one deposit and the change")

            # withdraw: B takes 3 coins out to its own transparent address
            mine(1)
            empty_now = header()["reward"]
            before = pq()
            out = wallet("\n\n", *b_args, "pq_withdraw", "3")
            wd_txid, wd_fee, wd_seconds = sent(out, "Withdrawal")
            check(pool() == [wd_txid], "wallet B: withdrawal of 3 proven (%.0f s) and accepted by the transaction pool" % wd_seconds)
            # The wallet does not know about the withdrawal in the transaction pool, so asked
            # again it builds a second, different withdrawal of the same note.
            out = wallet("\n\n", *b_args, "pq_withdraw", "3")
            check("refused the post-quantum payment" in out and pool() == [wd_txid],
                  "a second withdrawal of the same note is proven by the wallet and refused by the transaction pool")
            withdraw_hex = post(RPC, "/get_transactions", {"txs_hashes": [wd_txid]})["txs"][0]["as_hex"]
            check(len(withdraw_hex) == 2 * (2 + 49152 + 163), "the withdrawal is the 49,152-byte frame and a 163-byte descriptor")
            mine(1)
            h_wd = height() - 1
            info = pq()
            check(block_txs(h_wd) == [wd_txid], "withdrawal mined in block %d" % h_wd)
            check(info["balance"] == before["balance"] - 3 * COIN - wd_fee and info["notes"] == before["notes"] + 2,
                  "pool: minus the 3 coins and the fee")
            check(abs(header()["reward"] - empty_now - wd_fee) < 10 ** 9, "the miner of block %d is paid the fee, not the 3 coins" % h_wd)
            check(pq_balance(b_args) == (COIN - wd_fee, 2), "wallet B keeps 1 coin minus the fee in the pool")
            wallet("\n", *b_args, "refresh")
            check(balance(b_args) == (3 * COIN, 0), "wallet B's transparent balance is 3 coins, still locked")

            # a second time, without its descriptor, with another descriptor
            r = submit(withdraw_hex)
            check(r["status"] != "OK" or pool() == [], "the mined withdrawal cannot be submitted again")
            r = submit(withdraw_hex[:-326])
            check(r["status"] != "OK", "the withdrawal without its descriptor is refused: the whole fee would be the miner's")
            changed = bytearray.fromhex(withdraw_hex)
            changed[-163 + 8] ^= 1
            r = submit(changed.hex())
            check(r["status"] != "OK", "the withdrawal with another output address is refused")
            changed = bytearray.fromhex(withdraw_hex)
            changed[-163] ^= 1
            r = submit(changed.hex())
            check(r["status"] != "OK", "the withdrawal with another amount is refused")
            check(pool() == [] and pq() == info, "none of them changed anything")

            # disconnect the withdrawal's block and mine it again
            pop(1)
            check(pq()["balance"] == before["balance"] and pool() == [wd_txid], "block %d disconnected: the 3 coins are back in the pool, the withdrawal waits" % h_wd)
            mine(1)
            check(block_txs(h_wd) == [wd_txid] and pq() == info, "mined again in block %d, pool state as before" % h_wd)

            # the withdrawn output is an ordinary output: it unlocks and can be spent
            mine(12)
            wallet("\n", *b_args, "refresh")
            check(balance(b_args) == (3 * COIN, 3 * COIN), "after 12 blocks wallet B's 3 coins are unlocked")
            out = wallet("\ny\n", *b_args, "transfer", address, "1")
            check("Transaction successfully submitted" in out, "wallet B spends the withdrawn output in an ordinary transaction")
            spend = pool()
            mine(1)
            check(len(spend) == 1 and block_txs(height() - 1) == spend, "and it is mined")
            wallet("\n", *b_args, "refresh")
            total_b, _ = balance(b_args)
            check(COIN < total_b < 2 * COIN, "wallet B has its change of just under 2 coins")
            before = pq()
            stop_node(node)
            node = start_node()
            check(pq() == before and pq_balance(b_args) == (COIN - wd_fee, 2), "the same after a restart")
            wallets_final = before
        finally:
            try:
                post(RPC + 10, "/stop_daemon", {})
                wait_down(other)
            except Exception:
                other.kill()
    finally:
        try:
            stop_node(node)
        except Exception:
            node.kill()

    # --- a mainnet node ---------------------------------------------------------------------
    main_dir = os.path.join(work, "mainnet")
    main_log = os.path.join(work, "mainnet.log")
    out = open(os.path.join(work, "mainnet.out"), "ab")
    main_node = subprocess.Popen([daemon, "--data-dir", main_dir, "--p2p-bind-ip", "127.0.0.1", "--p2p-bind-port", str(MAIN_P2P),
                                  "--rpc-bind-ip", "127.0.0.1", "--rpc-bind-port", str(MAIN_RPC), "--no-zmq", "--no-igd",
                                  "--offline", "--non-interactive", "--disable-dns-checkpoints", "--check-updates", "disabled",
                                  "--log-level", "1", "--log-file", main_log], stdout=out, stderr=out)
    try:
        wait_up(MAIN_RPC)
        check(post(MAIN_RPC, "/get_info", {})["nettype"] == "mainnet", "a mainnet daemon is running (offline, empty directory)")
        info = rpc("get_pq_info", port=MAIN_RPC)
        check(info["permitted"] and not info["active"] and info["balance"] == 0 and info["blocks"] == 0
              and info["activation_height"] == MAINNET_PQ_HEIGHT,
              "mainnet: PQ pool waiting for the activation height %d" % MAINNET_PQ_HEIGHT)
        for label, tx_hex in (("payment", payment_hex), ("second spend", respend_hex), ("withdrawal", withdraw_hex)):
            r = submit(tx_hex, MAIN_RPC)
            check(r["status"] == "Failed" and r["invalid_input"], "mainnet refuses the PQ %s before activation" % label)
            r = post(MAIN_RPC, "/send_raw_transaction", {"tx_as_hex": tx_hex, "do_not_relay": False, "do_sanity_checks": False})
            check(r["status"] == "Failed" and r["invalid_input"], "mainnet refuses the PQ %s before activation, without sanity checks" % label)
        r = submit(deposit_hex, MAIN_RPC)
        check(r["status"] == "Failed" and r["invalid_input"], "mainnet refuses the deposit transaction")
        check(post(MAIN_RPC, "/get_transaction_pool_hashes", {}).get("tx_hashes", []) == [], "mainnet transaction pool is empty")
        post(MAIN_RPC, "/stop_daemon", {})
        wait_down(main_node)
        log = open(main_log, errors="replace").read()
        check("refused by the PQ rules: PQ payments are not active yet" in log
              and "PQ payments are not available on this network" not in log,
              "mainnet log: payments and the deposit were refused by the fork rule")
        check(info["root"] != "" and not os.path.exists(os.path.join(main_dir, "lmdb", "pq")),
              "the mainnet PQ pool is empty (its table lives in data.mdb)")
    finally:
        if main_node.poll() is None:
            main_node.kill()

    print("\n%d checks passed. Regtest state before the reorganisation: height %d, PQ pool %s; reorganised onto a chain of height %d; "
          "after the two-wallet round trip: PQ pool %s; proofs built in %.0f s and %.0f s"
          % (check.n, final_height, json.dumps(final, sort_keys=True), reorg_height, json.dumps(wallets_final, sort_keys=True),
             send_seconds, wd_seconds))


if __name__ == "__main__":
    main()
