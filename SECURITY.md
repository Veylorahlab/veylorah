# Security Policy

## Supported Versions

| Version | Supported |
| ------- | --------- |
| Latest mainnet release | Yes |
| Older mainnet releases | No. Please upgrade to the latest release |
| FCMP++ public testnet builds | Testing only. Reports are welcome, but testnet coins have no value |

## Reporting a Vulnerability

Please do not open a public issue, pull request or discussion for a security problem.

Report it privately in one of these ways:

1. On this repository, open the **Security** tab and click **Report a vulnerability**.
2. Email security@veylorah.co.uk.

Please include:

- the affected component (node, wallet, RPC, build scripts) and the commit or release version
- the steps to reproduce, or a proof of concept
- the impact you expect
- whether the issue affects mainnet, the public testnet, or both

## What to Expect

- We aim to acknowledge a report within 3 working days.
- We aim to give a first assessment within 10 working days.
- We will keep you informed while a fix is prepared and tested.
- Fixes for consensus or wallet issues are released before the details are published, so that node operators have time to upgrade.
- We will credit you in the release notes if you would like that.

Please give us reasonable time to release a fix before you disclose the issue publicly.

## Scope

In scope: the code in this repository, including consensus rules, the wallet, peer-to-peer networking, RPC interfaces and the build and release scripts.

Out of scope: third-party pools, exchanges and explorers, and issues that need physical access to a user's device.
