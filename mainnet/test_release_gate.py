import contextlib
import importlib.util
import io
import json
from pathlib import Path
import shutil
import tempfile
import unittest
import configure
from test_configure import address

spec = importlib.util.spec_from_file_location('release_gate', Path(__file__).with_name('verify-release.py'))
gate = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gate)
ROOT = Path(__file__).resolve().parents[1]

class ReleaseGateTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        (self.root/'src').mkdir()
        (self.root/'mainnet').mkdir()
        shutil.copyfile(ROOT/'src/cryptonote_config.h', self.root/'src/cryptonote_config.h')
        inputs = self.root/'inputs.json'
        inputs.write_text(json.dumps({'network':'veylorah-mainnet-v1',
            'funding_addresses':[address(301+i*2,302+i*2) for i in range(4)],
            'seed_nodes':['85.190.118.82:58080','85.190.118.134:58080']}))
        with contextlib.redirect_stdout(io.StringIO()):
            self.manifest=configure.configure(inputs,self.root)
    def test_valid_production(self):
        self.assertEqual(gate.verify_source(self.root),self.manifest)
        self.assertEqual(len(gate.production_arguments(self.manifest)),10)
    def test_validation_header_rejected(self):
        p=self.root/'src/veylorah_mainnet_config.h'
        p.write_text(p.read_text().replace('validation_only = false','validation_only = true'))
        with self.assertRaisesRegex(ValueError,'configuration mismatch'):gate.verify_source(self.root)
    def test_manifest_changes_rejected(self):
        p=self.root/'mainnet/launch-manifest.json'
        for field,value in [('genesis_hash','0'*64),('network_id','0'*32),('genesis_nonce',0),('address_prefix',18),('policy',{})]:
            with self.subTest(field=field):
                m=dict(self.manifest);m[field]=value;p.write_text(json.dumps(m))
                with self.assertRaises(ValueError):gate.verify_source(self.root)
    def test_funding_header_change_rejected(self):
        p=self.root/'src/veylorah_mainnet_config.h'
        p.write_text(p.read_text().replace(self.manifest['inputs']['funding_addresses'][0],address(401,402)))
        with self.assertRaises(ValueError):gate.verify_source(self.root)
    def test_network_header_change_rejected(self):
        p=self.root/'src/cryptonote_config.h'
        s=p.read_text();start=s.index('  uint64_t const CRYPTONOTE_PUBLIC_ADDRESS_BASE58_PREFIX = 124;')
        a=s[:start];b=s[start:];b=b.replace(str(self.manifest['genesis_nonce']),str(self.manifest['genesis_nonce']+1),1)
        p.write_text(a+b)
        with self.assertRaises(ValueError):gate.verify_source(self.root)
    def test_duplicate_manifest_keys_rejected(self):
        p=self.root/'mainnet/launch-manifest.json';p.write_text('{"inputs":{},"inputs":{}}')
        with self.assertRaisesRegex(ValueError,'Duplicate JSON key'):gate.verify_source(self.root)
    def test_missing_manifest_rejected(self):
        (self.root/'mainnet/launch-manifest.json').unlink()
        with self.assertRaises(OSError):gate.verify_source(self.root)

if __name__=='__main__':unittest.main()
