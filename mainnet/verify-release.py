#!/usr/bin/env python3
"""Fail-closed production gate. Reproduce the frozen manifest, then verify compiled identity."""
import argparse
import contextlib
import io
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import configure

def unique_object(pairs):
    out = {}
    for key, value in pairs:
        if key in out:
            raise ValueError('Duplicate JSON key: ' + key)
        out[key] = value
    return out

def verify_source(root):
    root = Path(root)
    manifest = json.loads((root/'mainnet/launch-manifest.json').read_text(), object_pairs_hook=unique_object)
    # Regenerate in isolation: no source edits and no DNS/network calls.
    with tempfile.TemporaryDirectory(prefix='veylorah-verify-') as directory:
        temp = Path(directory)
        (temp/'src').mkdir()
        (temp/'mainnet').mkdir()
        shutil.copyfile(root/'src/cryptonote_config.h', temp/'src/cryptonote_config.h')
        inputs = temp/'public-inputs.json'
        inputs.write_text(json.dumps(manifest['inputs']))
        with contextlib.redirect_stdout(io.StringIO()):
            expected = configure.configure(inputs, temp)
        if manifest != expected:
            raise ValueError('Frozen manifest is inconsistent with canonical launch inputs and policy')
        for name in ('cryptonote_config.h', 'veylorah_mainnet_config.h'):
            if (root/'src'/name).read_bytes() != (temp/'src'/name).read_bytes():
                raise ValueError('Production source configuration mismatch: ' + name)
    return manifest

def production_arguments(manifest):
    return ['--production', manifest['genesis_hash'], manifest['manifest_sha256'], manifest['network_id'],
            *manifest['inputs']['funding_addresses'], *manifest['inputs']['seed_nodes']]

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--binary', type=Path)
    mode.add_argument('--source-only', action='store_true',
                      help='check production launch inputs before building; does not verify any binary')
    args = parser.parse_args()
    try:
        manifest = verify_source(Path(__file__).resolve().parents[1])
        if not args.source_only:
            subprocess.run([str(args.binary.resolve()), *production_arguments(manifest)], check=True)
    except (OSError, ValueError, KeyError, TypeError, subprocess.CalledProcessError) as exc:
        parser.exit(1, 'PRODUCTION VERIFICATION FAILED: ' + str(exc) + '\n')
    if args.source_only:
        print('Production source inputs agree. Compiled binaries have NOT been verified.')
    else:
        print('Production source, manifest and compiled identity agree. This is not security certification.')

if __name__ == '__main__':
    main()
