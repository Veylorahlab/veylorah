"""Prevent accidental use of ordinary production build directories in local QA."""
import json
from pathlib import Path
import re
import subprocess


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError('Duplicate launch manifest key: ' + key)
        result[key] = value
    return result


def check_qa_build(source, binaries):
    source, binaries = Path(source), Path(binaries)
    header = (source/'src/veylorah_mainnet_config.h').read_text()
    for field in ('configured', 'validation_only'):
        if not re.search(r'^constexpr bool ' + field + r' = true;$', header, re.MULTILINE):
            raise ValueError('Local smoke requires configured=true and validation_only=true source')
    manifest = json.loads((source/'mainnet/launch-manifest.json').read_text(), object_pairs_hook=unique_object)
    genesis = manifest['genesis_hash']
    if not isinstance(genesis, str) or not re.fullmatch('[0-9a-f]{64}', genesis):
        raise ValueError('Invalid QA genesis hash')
    # The manifest intentionally has no mode field: QA and production share
    # their test identity. Build mode lives in the header and native checker.
    subprocess.run([str((binaries/'veylorah_release_check').resolve()), '--qa', genesis], check=True)
    return genesis
