"""Exercise release-script gating with real configuration validation and a fake compiler.

These tests do not claim to compile native binaries. Native checker tests live in security/.
"""
import contextlib
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
import configure
from test_configure import address

ROOT = Path(__file__).resolve().parents[1]

class BuildModeTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        for part in ('src', 'mainnet', 'tools', 'build/release/bin'):
            (self.root/part).mkdir(parents=True)
        for name in ('build-linux.sh', 'verify-release.py', 'configure.py'):
            shutil.copyfile(ROOT/'mainnet'/name, self.root/'mainnet'/name)
        for name in ('cryptonote_config.h', 'veylorah_mainnet_config.h'):
            shutil.copyfile(ROOT/'src'/name, self.root/'src'/name)
        # Compile stand-in keeps these orchestration tests fast. The production
        # validator itself is real; only expensive native compilation is replaced.
        compiler = self.root/'tools/cmake'
        compiler.write_text('''#!/usr/bin/env python3
from pathlib import Path
import os,sys
p=Path('compiler-called');p.write_text(p.read_text()+'call\\n' if p.exists() else 'call\\n')
if '--build' in sys.argv:
    b=Path('build/release/bin')
    for name in ('veylorahd','veylorah-wallet-cli','veylorah-wallet-rpc'):
        (b/name).write_text('native target stand-in\\n')
    checker=b/'veylorah_release_check'
    checker.write_text('#!/usr/bin/env python3\\nimport os,sys\\nfrom pathlib import Path\\nPath("checker-arguments").write_text(" ".join(sys.argv[1:]))\\nsys.exit(int(os.environ.get("CHECKER_RESULT","0")))\\n')
    checker.chmod(0o700)
''')
        compiler.chmod(0o700)
        self.env = dict(os.environ, PATH=str(self.root/'tools')+os.pathsep+os.environ['PATH'])
        self.bin = self.root/'build/release/bin'

    def configure_production(self):
        p=self.root/'inputs.json'
        p.write_text(json.dumps({'network':'veylorah-mainnet-v1',
            'funding_addresses':[address(701+i*2,702+i*2) for i in range(4)],
            'seed_nodes':['85.190.118.82:58080','85.190.118.134:58080']}))
        with contextlib.redirect_stdout(io.StringIO()):
            return configure.configure(p,self.root)

    def run_build(self,*args):
        return subprocess.run(['bash',str(self.root/'mainnet/build-linux.sh'),*args],
                              env=self.env,capture_output=True,text=True,timeout=30)

    def test_default_is_explicitly_development(self):
        (self.bin/'veylorah-old-stale').write_text('do not hash me')
        (self.bin/'SHA256SUMS').write_text('old production checksums')
        result=self.run_build()
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertFalse((self.bin/'SHA256SUMS').exists())
        self.assertIn('NOT been verified',(self.bin/'BUILD-MODE.txt').read_text())
        self.assertNotIn('old-stale',(self.bin/'SHA256SUMS.development').read_text())
        checked=subprocess.run(['sha256sum','-c','SHA256SUMS.development'],cwd=self.bin,capture_output=True)
        self.assertEqual(checked.returncode,0,checked.stderr)

    def test_missing_manifest_rejects_before_build(self):
        (self.bin/'SHA256SUMS').write_text('stale')
        result=self.run_build('--production')
        self.assertNotEqual(result.returncode,0)
        self.assertIn('PRODUCTION VERIFICATION FAILED',result.stderr)
        self.assertFalse((self.root/'compiler-called').exists())
        self.assertFalse((self.bin/'SHA256SUMS').exists())

    def test_qa_source_rejects_before_build(self):
        self.configure_production()
        p=self.root/'src/veylorah_mainnet_config.h'
        p.write_text(p.read_text().replace('validation_only = false','validation_only = true'))
        result=self.run_build('--production')
        self.assertNotEqual(result.returncode,0)
        self.assertIn('configuration mismatch',result.stderr)
        self.assertFalse((self.root/'compiler-called').exists())

    def test_compiled_checker_failure_blocks_production_checksums(self):
        self.configure_production()
        self.env['CHECKER_RESULT']='1'
        result=self.run_build('--production')
        self.assertNotEqual(result.returncode,0)
        self.assertTrue((self.root/'compiler-called').exists())
        self.assertFalse((self.bin/'SHA256SUMS').exists())
        self.assertFalse((self.bin/'BUILD-MODE.txt').exists())

    def test_production_invokes_compiled_identity_gate(self):
        manifest=self.configure_production()
        result=self.run_build('--production')
        self.assertEqual(result.returncode,0,result.stderr)
        args=(self.root/'checker-arguments').read_text().split()
        self.assertEqual(args,['--production',manifest['genesis_hash'],manifest['manifest_sha256'],manifest['network_id'],*manifest['inputs']['funding_addresses'],*manifest['inputs']['seed_nodes']])
        self.assertTrue((self.bin/'SHA256SUMS').exists())
        self.assertFalse((self.bin/'SHA256SUMS.development').exists())
        self.assertIn('not security certification',(self.bin/'BUILD-MODE.txt').read_text())

    def test_invalid_parallelism_does_not_build(self):
        self.env['BUILD_JOBS']='0'
        result=self.run_build()
        self.assertEqual(result.returncode,2)
        self.assertFalse((self.root/'compiler-called').exists())

    def test_unknown_option_does_not_build(self):
        result=self.run_build('--release')
        self.assertEqual(result.returncode,2)
        self.assertFalse((self.root/'compiler-called').exists())

if __name__=='__main__':unittest.main()
