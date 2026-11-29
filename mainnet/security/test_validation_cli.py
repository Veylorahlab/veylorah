#!/usr/bin/env python3
"""Negative CLI regressions for a disposable validation-only daemon build."""
import argparse
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('daemon', type=Path)
args = parser.parse_args()
binary = str(args.daemon.resolve())
# No server is intended to start. Documentation-only IPs are used for rejected cases.
cases = [
    ['--testnet', '--p2p-use-ipv6', '--p2p-bind-ipv6-address', '::'],
    ['--p2p-bind-ip', '0.0.0.0'],
    ['--rpc-bind-ip', '0.0.0.0'],
    ['--p2p-use-ipv6', '--p2p-bind-ipv6-address', '::'],
    ['--rpc-use-ipv6', '--rpc-bind-ipv6-address', '::'],
    ['--rpc-restricted-bind-port', '45989', '--rpc-restricted-bind-ip', '0.0.0.0'],
    ['--rpc-use-ipv6', '--rpc-bind-ipv6-address', '::1', '--rpc-restricted-bind-port', '45989', '--rpc-restricted-bind-ipv6-address', '::'],
    ['--zmq-pub', 'tcp://0.0.0.0:45990'],
    ['--proxy', '192.0.2.1:9050'],
    ['--tx-proxy', 'tor,127.0.0.1:9050'],
    ['--anonymous-inbound', 'invalid.onion,127.0.0.1:45991'],
    ['--bootstrap-daemon-address', '192.0.2.1:18081'],
    ['--bootstrap-daemon-proxy', '192.0.2.1:9050'],
    ['--enable-dns-blocklist'],
    ['--igd', 'enabled'],
    ['--seed-node', '192.0.2.1:58080'],
    ['--add-peer', '192.0.2.1:58080'],
    ['--add-priority-node', '192.0.2.1:58080'],
    ['--add-exclusive-node', 'localhost:58080'],
]
reasons = [
    'IPv6 P2P bind must be ::1',
    'IPv4 P2P/RPC binds must be 127.0.0.1',
    'IPv4 P2P/RPC binds must be 127.0.0.1',
    'IPv6 P2P bind must be ::1',
    'IPv6 RPC bind must be ::1',
    'restricted IPv4 RPC bind must be 127.0.0.1',
    'restricted IPv6 RPC bind must be ::1',
    'ZMQ must be disabled',
    *(['proxies, anonymous listeners and bootstrap daemons are disabled'] * 5),
    'DNS blocklist lookups are disabled',
    'UPnP must be disabled',
    'seed-node requires numeric loopback host:port',
    'add-peer requires numeric loopback host:port',
    'add-priority-node requires numeric loopback host:port',
    'add-exclusive-node requires numeric loopback host:port',
    'ZMQ must be disabled',
    'online validation requires explicit loopback --add-exclusive-node peers',
]
with tempfile.TemporaryDirectory(prefix='vey-isolation-negative-') as directory:
    base = ['--non-interactive', '--data-dir', directory,
            '--p2p-bind-ip', '127.0.0.1', '--rpc-bind-ip', '127.0.0.1',
            '--no-zmq', '--igd', 'disabled', '--add-exclusive-node', '127.0.0.1:45999']
    runs = []
    for case in cases:
        command = list(base)
        # Override scalar bind settings without triggering duplicate-option parse errors.
        for key in ('--p2p-bind-ip', '--rpc-bind-ip', '--igd'):
            if key in case:
                pos = command.index(key)
                del command[pos:pos + 2]
        runs.append(command + case)
    runs.append([x for x in base if x != '--no-zmq'])
    pos = base.index('--add-exclusive-node')
    runs.append(base[:pos] + base[pos + 2:])
    assert len(reasons) == len(runs)
    for index, (flags, reason) in enumerate(zip(runs, reasons), 1):
        result = subprocess.run([binary, *flags], capture_output=True, text=True, timeout=10)
        output = result.stdout + result.stderr
        assert result.returncode != 0, (index, 'unsafe invocation succeeded', output)
        assert 'Validation isolation:' in output, (index, 'did not reach isolation gate', output)
        assert reason in output, (index, 'wrong rejection reason', reason, output)
        assert 'Initializing core' not in output, (index, 'node initialized before rejection', output)
print(f'PASS {len(runs)} daemon isolation rejections before node initialization')
