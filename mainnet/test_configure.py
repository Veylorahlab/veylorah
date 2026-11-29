import unittest,tempfile,json,shutil
from pathlib import Path
import configure as c
ROOT=Path(__file__).resolve().parents[1]
def address(spend,view,prefix=124):
 raw=bytes([prefix])+c.encode_point(c.mul(c.BASE,spend))+c.encode_point(c.mul(c.BASE,view));raw+=c.keccak(raw)[:4];out=''
 sizes={v:k for k,v in c.SIZES.items()}
 for i in range(0,len(raw),8):
  part=raw[i:i+8];n=int.from_bytes(part,'big');s=''
  while n:n,k=divmod(n,58);s=c.ALPHABET[k]+s
  out+=s.rjust(sizes[len(part)],'1')
 return out
class ConfigureTests(unittest.TestCase):
 def test_duplicate_input_keys_rejected_before_writes(self):
  for raw in ['{"network":"one","network":"two"}', '{"funding_addresses":[],"funding_addresses":[]}', '{"seed_nodes":[],"seed_nodes":[]}']:
   with self.subTest(raw=raw),tempfile.TemporaryDirectory() as t:
    root=Path(t);p=root/'input.json';p.write_text(raw)
    with self.assertRaisesRegex(ValueError,'Duplicate JSON key'):c.configure(p,root)
    self.assertEqual(sorted(x.name for x in root.iterdir()),['input.json'])
 def test_keccak_vector(self):self.assertEqual(c.keccak(b'').hex(),'c5d2460186f7233c927e7db2dcc703c0e500b653ca82273b7bfad8045d85a470')
 def test_keccak_padding_boundary(self):self.assertEqual(c.keccak(bytes(range(135))).hex(),'cbdfd9dee5faad3818d6b06f95a219fd290b0e1706f6a82e5a595b9ce9faca62')
 def test_existing_genesis_vector(self):self.assertEqual(c.genesis_hash(c.ORIGINAL_TX,417240),'ba3e48688ba78d04bf83ed30544e4b4475e34c6f51e80915e7f343844a45c46b')
 def test_address(self):self.assertEqual(c.decode_address(address(201,202))[0],c.encode_point(c.mul(c.BASE,201)))
 def test_wrong_network(self):
  with self.assertRaises(ValueError):c.decode_address(address(201,202,121))
 def test_checksum(self):
  a=address(201,202)
  with self.assertRaises(ValueError):c.decode_address(a[:-1]+('1' if a[-1]!='1' else '2'))
 def test_fixture_rejection(self):
  for s in range(101,109):
   with self.assertRaises(ValueError):c.decode_address(address(s,202))
 def test_low_order(self):self.assertFalse(c.valid_point(bytes([1])+bytes(31)))
 def test_freeze_and_no_overwrite(self):
  with tempfile.TemporaryDirectory() as t:
   r=Path(t);(r/'mainnet').mkdir();(r/'src').mkdir();shutil.copy(ROOT/'src/cryptonote_config.h',r/'src/cryptonote_config.h')
   m={'network':'veylorah-mainnet-v1','funding_addresses':[address(201+i*2,202+i*2) for i in range(4)],'seed_nodes':['85.190.118.82:58080','85.190.118.134:58080']};f=r/'input.json';f.write_text(json.dumps(m))
   first=c.configure(f,r);again=c.configure(f,r);self.assertEqual(first,again)
   self.assertNotEqual(first['genesis_hash'],c.genesis_hash(c.ORIGINAL_TX,417240))
   self.assertIn('configured = true',(r/'src/veylorah_mainnet_config.h').read_text())
   m['seed_nodes'][0]='85.190.118.83:58080';f.write_text(json.dumps(m))
   with self.assertRaises(ValueError):c.configure(f,r)
 def test_duplicate_spend_key(self):
  with tempfile.TemporaryDirectory() as t:
   f=Path(t)/'input.json';f.write_text(json.dumps({'network':'veylorah-mainnet-v1','funding_addresses':[address(201,202)]*4,'seed_nodes':['85.190.118.82:58080','85.190.118.134:58080']}))
   with self.assertRaises(ValueError):c.configure(f,Path(t))
 def test_invalid_seed_addresses(self):
  for host in ['0.0.0.0','999.999.999.999','127.0.0.1','10.0.0.1','172.16.0.1','192.168.1.1','169.254.1.1','224.0.0.1','255.255.255.255','100.64.0.1','192.0.2.1','198.51.100.1','203.0.113.1','2130706433','127.1','01.2.3.4','localhost','seed.localhost','seed.local','seed.test','seed.example.com','seed..com','-seed.org','seed-.org','seed.org.','seed_1.org','seed.org/evil','seed.org\\evil','seed.org\n','::1']:
   with self.subTest(host=host), self.assertRaises(ValueError):c.validate_seed(host+':58080')
 def test_seed_normalization(self):
  self.assertEqual(c.validate_seed('SEED.VEYLORAH.NET:58080'),'seed.veylorah.net:58080')
  self.assertEqual(c.validate_seed('85.190.118.82:58080'),'85.190.118.82:58080')
  for seed in ['seed.veylorah.net:80','seed.veylorah.net:058080',None,42,{}]:
   with self.subTest(seed=seed),self.assertRaises(ValueError):c.validate_seed(seed)
 def test_case_duplicate_seeds_rejected(self):
  with tempfile.TemporaryDirectory() as t:
   f=Path(t)/'input.json';f.write_text(json.dumps({'network':'veylorah-mainnet-v1','funding_addresses':[address(201+i*2,202+i*2) for i in range(4)],'seed_nodes':['SEED.VEYLORAH.NET:58080','seed.veylorah.net:58080']}))
   with self.assertRaises(ValueError):c.configure(f,Path(t))
 def test_secrets_rejected(self):
  with tempfile.TemporaryDirectory() as t:
   f=Path(t)/'input.json';f.write_text(json.dumps({'private_key':'do-not-use'}))
   with self.assertRaises(ValueError):c.configure(f,Path(t))
if __name__=='__main__':unittest.main()
