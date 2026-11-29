#!/usr/bin/env python3
"""Local validation-only mainnet harness. Never run against public funds."""
import argparse, json, os, secrets, socket, subprocess, tempfile, time, sys, threading, re
from pathlib import Path
from urllib.request import Request, build_opener, ProxyHandler
from qa_preflight import check_qa_build

ROOT = Path(__file__).resolve().parents[2]
p = argparse.ArgumentParser(description=__doc__)
p.add_argument("bin", type=Path, help="directory containing veylorahd and veylorah-wallet-rpc")
p.add_argument("--small-pool", action="store_true", help="Exercise whole-pool decoy selection on an early private chain")
args = p.parse_args()
try:
    GENESIS = check_qa_build(ROOT/"source", args.bin)
except (OSError, ValueError, KeyError, TypeError, subprocess.CalledProcessError) as exc:
    p.exit(1, "QA PREFLIGHT FAILED: " + str(exc) + "\n")
def port():
    with socket.socket() as s:
        s.bind(("127.0.0.1",0))
        return s.getsockname()[1]
ports = set()
while len(ports)<5: ports.add(port())
dp,wp,pp,dp2,pp2=ports
node = f"http://127.0.0.1:{dp}"
wallet = f"http://127.0.0.1:{wp}"
secret=secrets.token_hex(24)
opener=build_opener(ProxyHandler({}))
def call(url, method, params=None, plain=False):
    body=params or {}
    if not plain: body={"jsonrpc":"2.0","id":"pilot","method":method,"params":body}
    req=Request(url+("/"+method if plain else "/json_rpc"),data=json.dumps(body).encode(),headers={"Content-Type":"application/json"})
    if url==wallet:
        # libcurl keeps the challenge and authenticated request on one connection.
        cmd=["curl","--silent","--show-error","--fail","--noproxy","*","--digest","--user","pilot:"+secret,"--max-time","60","--header","Content-Type: application/json","--data-binary",json.dumps(body),req.full_url]
        result=subprocess.run(cmd,capture_output=True)
        if result.returncode: raise RuntimeError("wallet HTTP status: "+result.stderr.decode().strip())
        data=json.loads(result.stdout)
    else:
        with opener.open(req,timeout=60) as response: data=json.load(response)
    if "error" in data: raise RuntimeError(f"{method}: {data['error']}")
    result=data if plain else data["result"]
    if result.get("status","OK")!="OK": raise RuntimeError(f"{method}: {result['status']}")
    return result
def until(fn, seconds):
    end=time.monotonic()+seconds
    last=None
    while time.monotonic()<end:
        for process in processes:
            if process.poll() is not None: raise RuntimeError("Child exited: "+str(process.returncode))
        try:
            result=fn()
            if result: return result
        except (OSError,RuntimeError) as exc: last=exc
        time.sleep(0.1 if args.small_pool else 1)
    raise RuntimeError(f"Timed out after {seconds}s. Last error: {last}")
processes=[]
with tempfile.TemporaryDirectory(prefix="veylorah-mainnet-qa-") as d:
    root=Path(d)
    os.chmod(root,0o700)
    os.mkdir(root/"wallets",0o700)
    def start(name, flags):
        binary=(args.bin/name).resolve()
        log=open(root/(name+str(len(processes))+".out"),"wb")
        try: processes.append(subprocess.Popen([str(binary)]+[str(x) for x in flags],cwd=root,stdout=log,stderr=subprocess.STDOUT))
        finally: log.close()
    try:
        start("veylorahd",["--non-interactive","--add-exclusive-node",f"127.0.0.1:{pp2}","--data-dir",root/"chain","--p2p-bind-ip","127.0.0.1","--p2p-bind-port",pp,"--rpc-bind-ip","127.0.0.1","--rpc-bind-port",dp,"--no-zmq","--fixed-difficulty","100","--check-updates","disabled","--disable-dns-checkpoints","--fast-block-sync","0"])
        header=until(lambda:call(node,"get_block_header_by_height",{"height":0}).get("block_header"),90)
        assert header["hash"]==GENESIS, "unexpected genesis"
        start("veylorahd",["--non-interactive","--add-exclusive-node",f"127.0.0.1:{pp}","--data-dir",root/"chain2","--p2p-bind-ip","127.0.0.1","--p2p-bind-port",pp2,"--rpc-bind-ip","127.0.0.1","--rpc-bind-port",dp2,"--no-zmq","--fixed-difficulty","100","--check-updates","disabled","--disable-dns-checkpoints","--fast-block-sync","0","--restricted-rpc"])
        node2=f"http://127.0.0.1:{dp2}"
        until(lambda:call(node2,"get_block_count")["count"]>=1,90)

        print("Private genesis verified:",GENESIS,flush=True)
        start("veylorah-wallet-rpc",["--no-dns","--daemon-address",node,"--trusted-daemon","--rpc-bind-ip","127.0.0.1","--rpc-bind-port",wp,"--rpc-login","pilot:"+secret,"--wallet-dir",root/"wallets","--shared-ringdb-dir",root/"ringdb","--log-file",root/"wallet-rpc.log","--log-level","2"])
        until(lambda:call(wallet,"get_version"),90)
        def w(m,**kw): return call(wallet,m,kw)
        def create(name): w("create_wallet",filename=name,password="",language="English")
        create("recipient"); dest=w("get_address")["address"];w("close_wallet")
        create("miner");addr=w("get_address")["address"]
        until(lambda:call(node,"start_mining",{"miner_address":addr,"threads_count":1,"do_background_mining":False,"ignore_battery":False},True),90)
        until(lambda:call(node,"get_block_count")["count"]>=(76 if args.small_pool else 100),360)
        call(node,"stop_mining",plain=True)
        for height in (16, 17, 50, 70 if args.small_pool else 90):
            block=json.loads(call(node,"get_block",{"height":height})["json"])
            outs=block["miner_tx"]["vout"]
            assert len(outs)==5, "funding outputs missing"
            subsidy=sum(x["amount"] for x in outs) # no transfers/fees yet
            pool=subsidy//5
            funds=[pool*w//1000 for w in (572,165,119)]
            funds.append(pool-sum(funds))
            assert [x["amount"] for x in outs]==[subsidy-pool]+funds
        print("On-chain funding split verified at four heights",flush=True)
        w("refresh")
        available=w("incoming_transfers",transfer_type="available")["transfers"]
        modern=sum(t["amount"] for t in available if t["unlocked"] and not t["frozen"] and t["block_height"]>=4)
        before=w("get_balance")
        assert before["unlocked_balance"]>modern+1000000000000,"legacy balance fixture missing"
        try:
            w("transfer",destinations=[{"amount":modern+1000000000000,"address":dest}])
        except RuntimeError as exc:
            assert "Insufficient mixable unlocked funds" in str(exc),str(exc)
            assert "Legacy funds remain in the wallet balance" in str(exc),str(exc)
        else: raise AssertionError("unmixable legacy shortfall did not fail clearly")
        after=w("get_balance")
        assert before["balance"]==after["balance"] and before["unlocked_balance"]==after["unlocked_balance"]
        print("Legacy shortfall rejected clearly with unchanged wallet balance",flush=True)
        if not args.small_pool:
            call(node,"start_mining",{"miner_address":addr,"threads_count":1,"do_background_mining":False,"ignore_battery":False},True)
        amount=1000000000000
        try:
            tx=w("transfer",destinations=[{"amount":amount,"address":dest}])["tx_hash"]
        except RuntimeError as exc:
            if "not enough outputs to use" not in str(exc): raise
            # Preserve diagnostics and fail this regression on the first attempt.
            # Never hide a sampler failure by waiting for a larger/more mature chain.
            lines=(root/"wallet-rpc.log").read_text(errors="replace").splitlines()
            for line in lines:
                if any(term in line for term in ("scanty", "Looking for ", "unlocked rct outputs", "not enough outputs to use")):
                    print("Decoy diagnostic:",line,flush=True)
            raise
        if args.small_pool:
            candidates=[int(x) for x in re.findall(r"(\d+) unlocked rct outputs",(root/"wallet-rpc.log").read_text(errors="replace"))]
            assert candidates and all(0<n<=275 for n in candidates), "fixture did not exercise whole-pool selection"
            print("Whole-pool native candidate counts:",candidates,flush=True)
            call(node,"start_mining",{"miner_address":addr,"threads_count":1,"do_background_mining":False,"ignore_battery":False},True)
        w("close_wallet");w("open_wallet",filename="recipient",password="")
        def paid():
            w("refresh")
            v=w("get_transfer_by_txid",txid=tx)["transfer"]
            return v.get("type")=="in" and v["amount"]==amount and v.get("confirmations",0)>=1
        until(paid,180)
        print("Confirmed wallet transfer:",tx,flush=True)
        if not args.small_pool:
            # Force several inputs, crossing the 1,000-candidate RPC chunk boundary.
            w("close_wallet");w("open_wallet",filename="miner",password="");w("refresh")
            amount=150*1000000000000
            tx=w("transfer",destinations=[{"amount":amount,"address":dest}])["tx_hash"]
            w("close_wallet");w("open_wallet",filename="recipient",password="")
            until(paid,180)
            transaction=call(node,"get_transactions",{"txs_hashes":[tx],"decode_as_json":True},True)
            inputs=len(json.loads(transaction["txs"][0]["as_json"])["vin"])
            assert inputs>=4,"multi-input request did not cross candidate chunk boundary"
            print("Confirmed multi-input wallet transfer:",tx,"inputs:",inputs,flush=True)
            # Repeat through an untrusted restricted node without disclosing legacy amounts.
            w("close_wallet");w("open_wallet",filename="miner",password="")
            until(lambda:call(node2,"get_block_count")["count"]>=call(node,"get_block_count")["count"]-1,180)
            w("set_daemon",address=node2,trusted=False)
            w("refresh")
            tx=w("transfer",destinations=[{"amount":amount,"address":dest}])["tx_hash"]
            w("close_wallet");w("open_wallet",filename="recipient",password="")
            until(paid,180)
            print("Confirmed untrusted restricted-node transfer:",tx,flush=True)
        call(node,"stop_mining",plain=True)
        height=call(node,"get_block_count")["count"]
        until(lambda:call(node2,"get_block_count")["count"]>=height,180)
        h1=call(node,"get_block_header_by_height",{"height":height-1})["block_header"]["hash"]
        h2=call(node2,"get_block_header_by_height",{"height":height-1})["block_header"]["hash"]
        assert h1==h2,"Peer chain mismatch"
        try:
            call(node2,"start_mining",{"miner_address":addr,"threads_count":1},True)
        except Exception: pass
        else: raise AssertionError("Restricted node exposed start_mining")
        os.environ['EXPECTED_GENESIS']=GENESIS
        sys.path.insert(0,str(ROOT/"platform/api"))
        from server import Explorer,Rpc,Server
        explorer=Explorer(Rpc(node2))
        assert explorer.info()['mode']=='mainnet'
        assert explorer.info()['public_launch'] is False
        assert len(explorer.block('16')['coinbase_outputs'])==5
        assert explorer.transaction(tx)['in_pool']==False
        api=Server(('127.0.0.1',0),explorer)
        threading.Thread(target=api.serve_forever,daemon=True).start()
        try:
            base='http://127.0.0.1:'+str(api.server_port)
            with opener.open(base+'/api/health') as response: assert json.load(response)['genesis']==GENESIS
            with opener.open(base+'/api/block/16') as response: assert len(json.load(response)['coinbase_outputs'])==5
            with opener.open(base+'/api/tx/'+tx) as response: assert json.load(response)['hash']==tx
        finally:api.shutdown();api.server_close()
        print('PASS: two-node sync, identical tip, restricted mining rejection, live explorer HTTP endpoints and confirmed transfer',flush=True)
    finally:
        for process in reversed(processes):
            if process.poll() is None:
                process.terminate()
                try: process.wait(timeout=20)
                except subprocess.TimeoutExpired: process.kill();process.wait()
