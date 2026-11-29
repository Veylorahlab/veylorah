#!/usr/bin/env python3
"""Freeze PUBLIC launch inputs into a mainnet candidate. Never accepts secret keys."""
import argparse,hashlib,json,re,struct,ipaddress
from pathlib import Path
MASK=(1<<64)-1
RC=[0x1,0x8082,0x800000000000808a,0x8000000080008000,0x808b,0x80000001,0x8000000080008081,0x8000000000008009,0x8a,0x88,0x80008009,0x8000000a,0x8000808b,0x800000000000008b,0x8000000000008089,0x8000000000008003,0x8000000000008002,0x8000000000000080,0x800a,0x800000008000000a,0x8000000080008081,0x8000000000008080,0x80000001,0x8000000080008008]
ROT=[[0,36,3,41,18],[1,44,10,45,2],[62,6,43,15,61],[28,55,25,21,56],[27,20,39,8,14]]
def rol(x,n):return ((x<<n)|(x>>(64-n)))&MASK if n else x
def keccak(data):
 rate=136;p=bytearray(data)+bytearray(rate-len(data)%rate)
 p[len(data)]|=1;p[-1]|=128;a=[0]*25
 for off in range(0,len(p),rate):
  for i in range(rate//8):a[i]^=int.from_bytes(p[off+i*8:off+i*8+8],'little')
  for rc in RC:
   c=[a[x]^a[x+5]^a[x+10]^a[x+15]^a[x+20] for x in range(5)]
   d=[c[(x-1)%5]^rol(c[(x+1)%5],1) for x in range(5)]
   for x in range(5):
    for y in range(5):a[x+5*y]^=d[x]
   b=[0]*25
   for x in range(5):
    for y in range(5):b[y+5*((2*x+3*y)%5)]=rol(a[x+5*y],ROT[x][y])
   for x in range(5):
    for y in range(5):a[x+5*y]=b[x+5*y]^((~b[(x+1)%5+5*y])&b[(x+2)%5+5*y])
   a[0]^=rc
 return b''.join(x.to_bytes(8,'little') for x in a)[:32]
ALPHABET='123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz'
SIZES={2:1,3:2,5:3,6:4,7:5,9:6,10:7,11:8}
def decode_address(addr):
 if not isinstance(addr,str) or len(addr)!=95:raise ValueError('Use a 95-character standard Veylorah mainnet address')
 raw=b''
 for off in range(0,len(addr),11):
  part=addr[off:off+11];n=0
  for char in part:
   if char not in ALPHABET:raise ValueError('Invalid address character')
   n=n*58+ALPHABET.index(char)
  size=SIZES[len(part)]
  if n>=1<<(8*size):raise ValueError('Non-canonical address block')
  raw+=n.to_bytes(size,'big')
 if len(raw)!=69 or raw[0]!=124:raise ValueError('Wrong network or address type. Veylorah mainnet prefix 124 required')
 if keccak(raw[:-4])[:4]!=raw[-4:]:raise ValueError('Address checksum mismatch')
 for key in (raw[1:33],raw[33:65]):
  if not valid_point(key):raise ValueError('Invalid public key')
  if key in FIXTURES:raise ValueError('Publicly known devnet key is forbidden')
 return raw[1:33],raw[33:65]
P=2**255-19;D=(-121665*pow(121666,P-2,P))%P
BASE_Y=4*pow(5,P-2,P)%P
def recover_x(y,sign):
 x2=(y*y-1)*pow(D*y*y+1,P-2,P)%P;x=pow(x2,(P+3)//8,P)
 if x*x%P!=x2:x=x*pow(2,(P-1)//4,P)%P
 if x*x%P!=x2:raise ValueError('Point not on curve')
 if x%2!=sign:x=P-x
 return x
BASE=(recover_x(BASE_Y,0),BASE_Y)
def add(a,b):
 x,y=a;u,v=b;t=D*x*u*y*v%P
 return ((x*v+y*u)*pow(1+t,P-2,P)%P,(y*v+x*u)*pow(1-t,P-2,P)%P)
def mul(p,n):
 q=(0,1)
 while n:
  if n&1:q=add(q,p)
  p=add(p,p);n>>=1
 return q
def encode_point(p):return (p[1]|((p[0]&1)<<255)).to_bytes(32,'little')
def valid_point(key):
 n=int.from_bytes(key,'little');y=n&((1<<255)-1)
 if y>=P:return False
 try:p=(recover_x(y,n>>255),y)
 except ValueError:return False
 return mul(p,8)!=(0,1) and mul(p,2**252+27742317777372353535851937790883648493)==(0,1)
FIXTURES={encode_point(mul(BASE,n)) for n in range(101,109)}
def varint(n):
 out=bytearray()
 while n>=128:out.append((n&127)|128);n>>=7
 out.append(n);return bytes(out)
ORIGINAL_TX='013c01ff0001ffffffffffff03029b2e4c0281c0b02e7c53291a94d1d0cbff8883f8024f5142ee494ffbbd08807121017767aafcde9be00dcfd098715ebcf7f410daebc582fda69d24a28e9d0bc890d1'
def genesis_hash(tx,nonce):
 blob=b'\x01\x00\x00'+bytes(32)+struct.pack('<I',nonce)+keccak(bytes.fromhex(tx))+b'\x01'
 return keccak(varint(len(blob))+blob).hex()
def validate_seed(seed):
 """Canonical public IPv4 or DNS endpoint. Does not resolve DNS or contact peers."""
 if not isinstance(seed,str) or seed.count(':')!=1:
  raise ValueError('Seed must be a public IPv4 or DNS name followed by :58080')
 host,port=seed.rsplit(':',1)
 if port!='58080' or not host or host!=host.strip():
  raise ValueError('Seed must use port 58080')
 host=host.lower()
 try:
  ip=ipaddress.IPv4Address(host)
 except ipaddress.AddressValueError:
  # Do not reinterpret malformed or legacy numeric IP forms as DNS names.
  if re.fullmatch(r'[0-9.]+',host):raise ValueError('Invalid IPv4 seed')
  labels=host.split('.')
  if len(host)>253 or len(labels)<2 or not re.fullmatch(r'[a-z]{2,63}',labels[-1]):
   raise ValueError('Seed must be a fully qualified public DNS name')
  for label in labels:
   if not re.fullmatch(r'[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?',label):
    raise ValueError('Invalid seed DNS label')
  if labels[-1] in ('localhost','local','test','invalid','example','onion','internal','home','lan') or any(x in ('localhost','example') for x in labels) or host.endswith(('example.com','example.net','example.org')):
   raise ValueError('Reserved or placeholder seed hostname')
 else:
  if not ip.is_global or ip.is_multicast or ip.is_reserved or ip.is_unspecified or ip.is_loopback or ip.is_link_local:
   raise ValueError('Public unicast IPv4 seed required')
  host=str(ip)
 return host+':58080'

def unique_object(pairs):
 result={}
 for key,value in pairs:
  if key in result:raise ValueError('Duplicate JSON key: '+key)
  result[key]=value
 return result

def configure(manifest_path,root):
 data=json.loads(Path(manifest_path).read_text(),object_pairs_hook=unique_object)
 expected={'network','funding_addresses','seed_nodes'}
 if set(data)!=expected:raise ValueError('Only network, funding_addresses and seed_nodes are accepted. Do not supply secrets.')
 if data['network']!='veylorah-mainnet-v1':raise ValueError('Wrong network identifier')
 addrs=data['funding_addresses'];seeds=data['seed_nodes']
 if not isinstance(addrs,list) or len(addrs)!=4:raise ValueError('Four public funding addresses required in allocation order')
 keys=[decode_address(a)[0] for a in addrs]
 if len(set(keys))!=4:raise ValueError('Funding destinations must use distinct spend keys')
 if not isinstance(seeds,list) or len(seeds)!=2:raise ValueError('Two distinct seed host:port entries required')
 seeds=[validate_seed(seed) for seed in seeds]
 if len(set(seeds))!=2:raise ValueError('Two distinct seed endpoints required')
 data['seed_nodes']=seeds
 policy={'funding_start':16,'funding_blocks':1576800,'weights':[572,165,119,144],'funding_divisor':5,'fees':'miner','tail_emission':True,'premine':False,'genesis_outputs':0,'genesis_amount_atomic':0}
 frozen={'inputs':data,'policy':policy,'release':'candidate-2-zero-genesis'}
 digest=hashlib.sha256(json.dumps(frozen,sort_keys=True,separators=(',',':')).encode()).hexdigest()
 output=root/'mainnet/launch-manifest.json'
 if output.exists() and json.loads(output.read_text(),object_pairs_hook=unique_object)['manifest_sha256']!=digest:raise ValueError('Launch inputs already frozen. Use a fresh candidate source tree to propose a new network.')
 raw=bytes.fromhex(digest);nonce=int.from_bytes(raw[:4],'little');network=list(raw[4:20])
 # Commit the launch manifest to genesis tx extra. No additional genesis allocation.
 # Version 1, unlock 60, one generation input at height 0, NO outputs.
 # Extra contains only the public manifest commitment. No inherited recipient.
 tx='013c01ff0000220220'+digest
 ghash=genesis_hash(tx,nonce)
 config=root/'src/cryptonote_config.h';s=config.read_text()
 a=s.index('  uint64_t const CRYPTONOTE_PUBLIC_ADDRESS_BASE58_PREFIX = 124;');b=s.index('  // Hash domain separators',a);part=s[a:b]
 part=re.sub(r'boost::uuids::uuid const NETWORK_ID = .*?;', 'boost::uuids::uuid const NETWORK_ID = {{'+','.join(hex(n) for n in network)+'}};',part)
 part=re.sub(r'std::string const GENESIS_TX = ".*?";',f'std::string const GENESIS_TX = "{tx}";',part)
 part=re.sub(r'uint32_t const GENESIS_NONCE = \d+;',f'uint32_t const GENESIS_NONCE = {nonce};',part)
 config.write_text(s[:a]+part+s[b:])
 header='#pragma once\n#include <array>\nnamespace veylorah_mainnet {\nconstexpr bool configured = true;\nconstexpr bool validation_only = false;\n'
 header+=f'constexpr char manifest_sha256[] = "{digest}";\n'
 header+='constexpr std::array<const char*, 4> funding_addresses{{'+','.join(json.dumps(x) for x in addrs)+'}};\n'
 header+='constexpr std::array<const char*, 2> seeds{{'+','.join(json.dumps(x) for x in seeds)+'}};\n}\n'
 (root/'src/veylorah_mainnet_config.h').write_text(header)
 frozen.update(manifest_sha256=digest,genesis_hash=ghash,genesis_nonce=nonce,network_id=bytes(network).hex(),address_prefix=124,p2p_port=58080,rpc_port=58081)
 output.write_text(json.dumps(frozen,indent=2)+'\n')
 print('Public launch inputs frozen. Genesis:',ghash)
 print('Rebuild and run the release verification suite before activation. This command does not launch a network.')
 return frozen
if __name__=='__main__':
 p=argparse.ArgumentParser(description=__doc__);p.add_argument('manifest');a=p.parse_args()
 try:configure(a.manifest,Path(__file__).resolve().parents[1])
 except (ValueError,KeyError,TypeError) as e:p.exit(2,str(e)+'\n')
