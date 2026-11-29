#!/usr/bin/env python3
"""Run a disposable offline QA node and reject runtime bootstrap enabling."""
import argparse,json,os,socket,subprocess,tempfile,time
from pathlib import Path
from urllib.request import Request,build_opener,ProxyHandler
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('daemon',type=Path)
a=parser.parse_args()
def free_port():
    with socket.socket() as s:
        s.bind(('127.0.0.1',0))
        return s.getsockname()[1]
rpc=free_port()
node='http://127.0.0.1:'+str(rpc)
opener=build_opener(ProxyHandler({}))
def call(path,data=None):
    request=Request(node+path,data=None if data is None else json.dumps(data).encode(),headers={'Content-Type':'application/json'})
    with opener.open(request,timeout=2) as response:return json.load(response)
with tempfile.TemporaryDirectory(prefix='vey-bootstrap-qa-') as d:
    with open(Path(d)/'node.log','w+') as log:
        p=subprocess.Popen([str(a.daemon.resolve()),'--non-interactive','--offline','--no-zmq','--igd','disabled','--data-dir',d,'--p2p-bind-ip','127.0.0.1','--rpc-bind-ip','127.0.0.1','--rpc-bind-port',str(rpc),'--rpc-ssl','disabled'],stdout=log,stderr=subprocess.STDOUT)
        try:
            end=time.monotonic()+20
            while True:
                assert p.poll() is None,'QA node exited'
                try:
                    info=call('/get_info')
                    break
                except OSError:
                    if time.monotonic()>end:raise
                    time.sleep(.1)
            result=call('/set_bootstrap_daemon',{'address':'http://192.0.2.1:18081'})
            assert result.get('status')!='OK',result
            assert not call('/get_info').get('bootstrap_daemon_address'), 'remote bootstrap remained configured'
            print('PASS offline QA startup and runtime remote bootstrap rejection')
        finally:
            p.terminate()
            try:p.wait(timeout=10)
            except subprocess.TimeoutExpired:p.kill();p.wait()
