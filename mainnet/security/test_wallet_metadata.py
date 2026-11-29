#!/usr/bin/env python3
"""Disposable native RPC identity/watch-only regression. Prints no wallet secrets."""
import argparse,json,os,secrets,socket,subprocess,sys,tempfile,time
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from qa_preflight import check_qa_build
p=argparse.ArgumentParser(description=__doc__);p.add_argument('bin',type=Path);a=p.parse_args()
genesis=check_qa_build(Path(__file__).resolve().parents[2],a.bin)
with socket.socket() as s:s.bind(('127.0.0.1',0));port=s.getsockname()[1]
secret=secrets.token_hex(24)
def call(method,**params):
 response=subprocess.run(['curl','--silent','--show-error','--fail','--noproxy','*','--digest','--user','tester:'+secret,'--max-time','30','--header','Content-Type: application/json','--data-binary',json.dumps({'jsonrpc':'2.0','id':'test','method':method,'params':params}),'http://127.0.0.1:'+str(port)+'/json_rpc'],capture_output=True,timeout=35)
 if response.returncode:raise RuntimeError('Wallet RPC not ready')
 data=json.loads(response.stdout)
 if 'error' in data:raise RuntimeError(method+' failed: '+str(data['error'].get('code')))
 return data['result']
with tempfile.TemporaryDirectory(prefix='vey-wallet-metadata-') as temp:
 root=Path(temp);os.chmod(root,0o700);(root/'wallets').mkdir(mode=0o700)
 with open(root/'rpc.log','wb') as log:
  process=subprocess.Popen([str((a.bin/'veylorah-wallet-rpc').resolve()),'--offline','--no-dns','--rpc-bind-ip','127.0.0.1','--rpc-bind-port',str(port),'--rpc-login','tester:'+secret,'--wallet-dir',str(root/'wallets'),'--shared-ringdb-dir',str(root/'rings'),'--log-file',str(root/'wallet.log')],stdout=log,stderr=subprocess.STDOUT)
  try:
   end=time.monotonic()+30
   while True:
    if process.poll() is not None:raise RuntimeError('RPC process exited')
    try:state=call('get_version');break
    except RuntimeError:
     if time.monotonic()>end:raise
     time.sleep(.2)
   assert state['wallet_open'] is False and state['watch_only'] is False
   assert state['network']=='unavailable' and state['genesis_hash']==''
   call('create_wallet',filename='owner',password=secret,language='English')
   state=call('get_version');assert state['wallet_open'] and not state['watch_only']
   assert state['network']=='mainnet' and state['genesis_hash']==genesis and state['configured'] and state['validation_only']
   address=call('get_address')['address'];view=call('query_key',key_type='view_key')['key'];call('close_wallet')
   call('generate_from_keys',filename='merchant-watch',password=secret,address=address,viewkey=view,spendkey='',restore_height=0,autosave_current=True)
   del view
   state=call('get_version');assert state['wallet_open'] and state['watch_only']
   assert state['genesis_hash']==genesis and state['network']=='mainnet'
   assert call('get_address')['address']==address
   call('close_wallet');state=call('get_version');assert not state['wallet_open'] and not state['watch_only']
   print('PASS: native closed, owner and watch-only RPC metadata; matching genesis and primary address; no private keys printed')
  finally:
   process.terminate()
   try:process.wait(timeout=15)
   except subprocess.TimeoutExpired:process.kill();process.wait()
