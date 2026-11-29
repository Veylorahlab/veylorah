#!/usr/bin/env python3
"""Regression matrix for production and QA checkers built from disposable identical inputs."""
import argparse
import json
from pathlib import Path
import subprocess

p=argparse.ArgumentParser(description=__doc__)
p.add_argument('--production-binary',type=Path,required=True)
p.add_argument('--qa-binary',type=Path,required=True)
p.add_argument('--manifest',type=Path,required=True)
a=p.parse_args()
m=json.loads(a.manifest.read_text())
prod=['--production',m['genesis_hash'],m['manifest_sha256'],m['network_id'],*m['inputs']['funding_addresses'],*m['inputs']['seed_nodes']]
count=0

def check(binary,args,expected,message=None):
 global count
 r=subprocess.run([str(binary.resolve()),*args],capture_output=True,text=True,timeout=30)
 assert (r.returncode==0)==expected,(args,r.returncode,r.stdout,r.stderr)
 if message:assert message in r.stdout+r.stderr,(args,r.stdout,r.stderr)
 count+=1

check(a.production_binary,prod,True,'PASS: PRODUCTION')
check(a.production_binary,[],False,'Usage:')
check(a.production_binary,['--production'],False,'Usage:')
check(a.production_binary,['--qa',m['genesis_hash']],False,'QA mode requires')
for i in range(1,len(prod)):
 bad=prod.copy();bad[i]='0'*len(bad[i]);check(a.production_binary,bad,False,'genesis does not match' if i==1 else 'mismatch')
check(a.qa_binary,['--qa',m['genesis_hash']],True,'QA ONLY')
check(a.qa_binary,prod,False,'validation-only build cannot pass production')
check(a.qa_binary,[],False,'Usage:')
check(a.qa_binary,['--qa','0'*64],False,'genesis does not match')
print('PASS:',count,'native release-mode and identity regression cases')
