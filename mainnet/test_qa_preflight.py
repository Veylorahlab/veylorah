import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from qa_preflight import check_qa_build

ROOT=Path(__file__).resolve().parents[1]

class QaPreflightTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)
        self.source=self.root/'source'
        self.bin=self.root/'bin'
        for p in (self.source/'src',self.source/'mainnet',self.bin):p.mkdir(parents=True)
        self.header=self.source/'src/veylorah_mainnet_config.h'
        self.header.write_text('constexpr bool configured = true;\nconstexpr bool validation_only = true;\n')
        self.manifest=self.source/'mainnet/launch-manifest.json'
        self.genesis='a'*64
        self.manifest.write_text(json.dumps({'genesis_hash':self.genesis}))
        for name in ('smoke.py','qa_preflight.py'):shutil.copyfile(ROOT/'mainnet'/name,self.source/'mainnet'/name)
        self.checker=self.bin/'veylorah_release_check'
        self.checker.write_text('#!/usr/bin/env python3\nimport sys\nsys.exit(0 if sys.argv[1:]==["--qa","' + self.genesis + '"] else 1)\n')
        self.checker.chmod(0o700)
        self.marker=self.root/'DAEMON_WAS_STARTED'
        daemon=self.bin/'veylorahd'
        daemon.write_text('#!/usr/bin/env python3\nfrom pathlib import Path\nPath('+repr(str(self.marker))+').touch()\n')
        daemon.chmod(0o700)

    def test_matching_qa_checker(self):
        self.assertEqual(check_qa_build(self.source,self.bin),self.genesis)

    def test_production_source_rejected(self):
        self.header.write_text(self.header.read_text().replace('validation_only = true','validation_only = false'))
        with self.assertRaisesRegex(ValueError,'validation_only=true'):check_qa_build(self.source,self.bin)

    def test_wrong_genesis_rejected_by_native_gate(self):
        self.manifest.write_text(json.dumps({'genesis_hash':'b'*64}))
        with self.assertRaises(subprocess.CalledProcessError):check_qa_build(self.source,self.bin)

    def test_missing_checker(self):
        self.checker.unlink()
        with self.assertRaises(OSError):check_qa_build(self.source,self.bin)

    def test_duplicate_manifest_rejected(self):
        self.manifest.write_text('{"genesis_hash":"' + self.genesis + '","genesis_hash":"' + self.genesis + '"}')
        with self.assertRaisesRegex(ValueError,'Duplicate'):check_qa_build(self.source,self.bin)

    def test_harness_starts_no_daemon_when_native_gate_rejects(self):
        self.checker.write_text('#!/bin/sh\nexit 1\n')
        result=subprocess.run(['python3',str(self.source/'mainnet/smoke.py'),str(self.bin)],capture_output=True,text=True,timeout=10)
        self.assertNotEqual(result.returncode,0)
        self.assertIn('QA PREFLIGHT FAILED',result.stderr)
        self.assertFalse(self.marker.exists())

if __name__=='__main__':unittest.main()
