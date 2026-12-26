#!/usr/bin/env python3
# Copyright (c) 2026, The Veylorah Project
"""End-to-end check of a hash-rooted account (test network and regtest only) on a regtest node.

A hash-rooted account is the wallet's account type whose keys all come from one master secret
by hashing (the Carrot key hierarchy), so that its owner knows preimages an attacker who can
compute discrete logarithms cannot get from the address. It is the prerequisite for the
recovery proof described in docs/pq-recovery.md; that proof is not part of this tree.

Starts a regression-test daemon on a fresh chain and checks, with veylorah-wallet-cli:

- an ordinary wallet A mines past the FCMP++/Carrot fork;
- wallet B is created with --hash-rooted-account and says so;
- A pays B, B receives and unlocks the payment;
- B spends to A in an ordinary transaction (an FCMP++ spend of an output whose key has a T
  component from the account itself), the transaction is mined and A receives it;
- B's change is in B's balance after a refresh and after reopening the wallet;
- B's seed restores the same address with --hash-rooted-account and a different, empty
  wallet without it;
- a hash-rooted account cannot be created on mainnet, and a hash-rooted wallet refuses
  spend-key message signatures.

usage: regtest-hash-rooted.py BUILD_DIR WORK_DIR

  BUILD_DIR   a build with the targets veylorah_regtest_daemon and simplewallet
  WORK_DIR    an empty or new directory for the chain, the wallets and the logs

Exit status 0 means every check passed.
"""
import json
import os
import re
import subprocess
import sys
import time
import urllib.request

RPC = 18481
P2P = 18480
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


class Checks:
    def __init__(self):
        self.n = 0

    def __call__(self, cond, what):
        self.n += 1
        print("%s %s" % ("ok  " if cond else "FAIL", what), flush=True)
        if not cond:
            raise SystemExit("check failed: " + what)


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    build, work = (os.path.abspath(a) for a in sys.argv[1:])
    os.makedirs(work, exist_ok=True)
    if os.listdir(work):
        raise SystemExit("WORK_DIR must be empty")
    check = Checks()

    regtest_daemon = os.path.join(build, "tests", "regtest", "veylorah_regtest_daemon")
    wallet_cli = os.path.join(build, "bin", "veylorah-wallet-cli")
    node_dir = os.path.join(work, "node")

    def wallet(stdin, *command, network=("--regtest",)):
        r = subprocess.run([wallet_cli, *network, "--password", "", "--daemon-address", "127.0.0.1:%d" % RPC,
                            "--trusted-daemon", "--daemon-ssl", "disabled", "--log-file", os.path.join(work, "wallet.log")]
                           + list(command),
                           input=stdin.encode(), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=1800)
        return r.stdout.decode(errors="replace")

    def address_of(out):
        return [l for l in out.splitlines() if "Primary address" in l][-1].split()[1]

    def height():
        return post(RPC, "/get_height", {})["height"]

    def mine(n, to):
        return rpc("generateblocks", {"amount_of_blocks": n, "wallet_address": to})

    def pool():
        return sorted(post(RPC, "/get_transaction_pool_hashes", {}).get("tx_hashes", []))

    def block_txs(h):
        return rpc("get_block", {"height": h}).get("tx_hashes", [])

    def balance(args):
        out = wallet("\n", *args, "balance")
        m = re.search(r"Balance: ([0-9.]+), unlocked balance: ([0-9.]+)", out)
        if not m:
            raise RuntimeError("no balance in: " + out)
        return tuple(int(round(float(x) * COIN)) for x in m.groups())

    out = open(os.path.join(work, "node.out"), "ab")
    node = subprocess.Popen([regtest_daemon, "--regtest", "--keep-fakechain", "--fixed-difficulty", "1",
                             "--data-dir", node_dir, "--p2p-bind-ip", "127.0.0.1", "--p2p-bind-port", str(P2P),
                             "--rpc-bind-ip", "127.0.0.1", "--rpc-bind-port", str(RPC), "--no-zmq", "--no-igd",
                             "--offline", "--non-interactive", "--disable-dns-checkpoints", "--check-updates",
                             "disabled", "--log-level", "1", "--log-file", os.path.join(work, "node.log")],
                            stdout=out, stderr=out)
    try:
        wait_up(RPC)
        wallet_a = os.path.join(work, "a")
        wallet_b = os.path.join(work, "b")
        a_args = ["--wallet-file", wallet_a]
        b_args = ["--wallet-file", wallet_b]

        address_a = address_of(wallet("\n", "--generate-new-wallet", wallet_a, "--mnemonic-language", "English", "address"))
        mine(90, address_a)
        hdr = rpc("get_last_block_header")["block_header"]
        check(hdr["major_version"] >= 17, "mined to height %d at fork version %d (FCMP++ and Carrot)" % (height(), hdr["major_version"]))

        # --- create the hash-rooted wallet --------------------------------------------
        out = wallet("\n", "--generate-new-wallet", wallet_b, "--mnemonic-language", "English", "--hash-rooted-account", "address")
        check("Account type: hash-rooted" in out, "wallet B created as a hash-rooted account")
        address_b = address_of(out)
        out = wallet("\n", *b_args, "wallet_info")
        check("hash-rooted account" in out, "wallet_info shows the account type after reopening")
        seed_out = wallet("\n", *b_args, "seed")
        words = [w for w in re.findall(r"^[a-z ]+$", seed_out, re.M) if len(w.split()) >= 8]
        seed = " ".join(" ".join(words).split())
        check(len(seed.split()) == 25, "wallet B shows a 25-word seed")

        # --- A pays B ------------------------------------------------------------------
        wallet("\n", *a_args, "refresh")
        out = wallet("\ny\n", *a_args, "transfer", address_b, "10")
        check("Transaction successfully submitted" in out, "wallet A pays 10 coins to the hash-rooted address")
        txs = pool()
        mine(1, address_a)
        check(len(txs) == 1 and block_txs(height() - 1) == txs, "the payment is mined")
        mine(10, address_a)
        wallet("\n", *b_args, "refresh")
        check(balance(b_args) == (10 * COIN, 10 * COIN), "wallet B has 10 unlocked coins")

        # --- B spends ------------------------------------------------------------------
        out = wallet("\ny\n", *b_args, "transfer", address_a, "3")
        check("Transaction successfully submitted" in out, "wallet B spends to A in an ordinary transaction")
        txs = pool()
        mine(1, address_a)
        spend_height = height() - 1
        check(len(txs) == 1 and block_txs(spend_height) == txs, "wallet B's transaction is mined in block %d" % spend_height)
        mine(10, address_a)
        wallet("\n", *a_args, "refresh")
        wallet("\n", *b_args, "refresh")
        total_b, unlocked_b = balance(b_args)
        check(6 * COIN < total_b < 7 * COIN, "wallet B keeps its change of just under 7 coins (%d)" % total_b)
        check(unlocked_b == total_b, "and it is unlocked after 10 blocks")
        out = wallet("\n", *a_args, "show_transfers", "in")
        check(re.search(r"\b%d\b.*\b3\.000000000000\b" % spend_height, out) is not None,
              "wallet A received the 3 coins in block %d" % spend_height)

        # --- second spend, from change -------------------------------------------------
        out = wallet("\ny\n", *b_args, "transfer", address_a, "1")
        check("Transaction successfully submitted" in out, "wallet B spends again, from its change")
        txs = pool()
        mine(1, address_a)
        check(len(txs) == 1 and block_txs(height() - 1) == txs, "and that is mined too")
        mine(10, address_a)
        wallet("\n", *b_args, "refresh")
        total_b2, _ = balance(b_args)
        check(5 * COIN < total_b2 < total_b - COIN, "wallet B's balance went down by the payment and its fee")

        # --- restoring the seed --------------------------------------------------------
        restored = os.path.join(work, "b-restored")
        out = wallet("\n", "--restore-deterministic-wallet", "--hash-rooted-account", "--generate-new-wallet", restored,
                     "--electrum-seed", seed, "--restore-height", "1", "address")
        check(address_of(out) == address_b, "the seed restores the same address with --hash-rooted-account")
        wallet("\n", "--wallet-file", restored, "refresh")
        check(balance(["--wallet-file", restored])[0] == total_b2, "and the restored wallet finds the same balance")
        plain = os.path.join(work, "b-plain")
        out = wallet("\n", "--restore-deterministic-wallet", "--generate-new-wallet", plain,
                     "--electrum-seed", seed, "--restore-height", "1", "address")
        check(address_of(out) != address_b, "restored without the option it is a different wallet")

        # --- refusals ------------------------------------------------------------------
        out = wallet("\n", *b_args, "sign", os.path.join(work, "node.out"))
        check("hash-rooted account can only sign messages with the view key" in out,
              "wallet B refuses a spend-key message signature")
        out = wallet("\n", "--generate-new-wallet", os.path.join(work, "mainnet-wallet"), "--mnemonic-language", "English",
                     "--hash-rooted-account", "--offline", "address", network=())
        check("test network and regtest only" in out and not os.path.exists(os.path.join(work, "mainnet-wallet.keys")),
              "no hash-rooted account on mainnet")
    finally:
        try:
            post(RPC, "/stop_daemon", {})
            node.wait(timeout=120)
        except Exception:
            node.kill()

    print("\n%d checks passed." % check.n)


if __name__ == "__main__":
    main()
