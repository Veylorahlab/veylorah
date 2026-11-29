# Native wallets and release scope

This package implements the native daemon, command-line wallet and wallet RPC server. It does not contain a finished desktop graphical wallet, Android app or iOS app. Inherited cross-compilation recipes are build infrastructure, not tested or signed Veylorah applications.

| Platform | Included implementation | Verification in this revision |
| --- | --- | --- |
| Linux | Native daemon, CLI wallet and wallet RPC source | Disposable native QA builds and private-chain transfers tested |
| Windows | Native source and inherited MinGW/depends recipes | No Veylorah Windows binary build or runtime test recorded |
| macOS | Native source and inherited native/depends recipes | No Intel/Apple Silicon Veylorah binary build, runtime test or notarization recorded |
| Android | Inherited native cross-compilation recipes | No installable wallet application, secure-key storage integration or device test |
| iOS | Core source only | No wallet application, signing project or device test |

## Linux build modes

Run from the source directory. The dependency list is in `../platform/Dockerfile.node`.

For local development and offline creation of funding addresses:

    bash mainnet/build-linux.sh

This writes `build/release/bin/SHA256SUMS.development` and `BUILD-MODE.txt`. It does not certify the binaries for production. An unconfigured node remains unable to start mainnet. Offline wallet creation works independently of a running node:

    ./build/release/bin/veylorah-wallet-cli --offline --generate-new-wallet ./founder-wallet

Use an interactive password. Save recovery words privately on the owner's device. Repeat with distinct wallet files for the four public funding destinations. After freezing the final genesis, restore recovery words locally into wallets built against that final genesis. Do not reuse a provisional chain cache.

After supplying and freezing the actual public launch inputs:

    python3 mainnet/configure.py /path/to/owner-inputs.json
    bash mainnet/build-linux.sh --production

Production mode checks the canonical source configuration before compiling and invokes the native production identity checker afterwards. QA configurations, missing manifests and failed compiled identity checks do not produce a production `SHA256SUMS`. Development builds remove any old production checksum file. The checksum list covers only the four intended executable targets and their build-mode record, excluding stale executables.

A successful production identity check establishes the compiled checker's agreement with the source launch identity. It is not a substitute for testing the daemon and wallets from that same build. Do not mix binaries from different build directories or launch identities.

## Wallet connection after actual activation

For a wallet using a public restricted node, substitute the real wallet-node hostname:

    ./veylorah-wallet-cli --wallet-file ./my-wallet --daemon-address wallet.YOUR_DOMAIN:443 --daemon-ssl enabled --untrusted-daemon

The private wallet keys remain on the user's device. The daemon endpoint is not a hosted wallet. Never expose wallet RPC publicly or ask users to enter recovery words into the explorer. Through untrusted nodes, ordinary transfers conservatively use eligible RingCT funds. Legacy bootstrap rewards remain visible and need a mixability check using the owner's own trusted node before ordinary selection can include them.

## Mining

The native daemon contains CPU mining support. Use a synchronized own node and a locally created wallet. Connect the CLI wallet to your own loopback daemon, then use its `start_mining 1` command to start one mining thread. `stop_mining` stops it. This mines on the daemon's machine, not on a phone connecting to it. Public restricted nodes intentionally reject mining-control commands. Mining pools and third-party miner integrations require separate compatible implementations and tests.

Do not use `--fixed-difficulty` on the public network. It belongs only in disposable isolated validation.

## Local QA harness

The smoke harness now checks that its source has `configured=true` and `validation_only=true`, and runs the sibling native checker in `--qa` mode before starting a daemon. The launch manifest has no build-mode field. Its genesis is supplied to the native checker, which verifies the QA build mode and genesis. Keep the daemon, wallet and checker together from the same build. This preflight does not cryptographically bind independently substituted executables.

The harness performs actual private-chain transfers, not test-wallet balances displayed as mainnet funds. It creates disposable wallets and removes successful test state.

## Distribution requirements still to complete

1. Build each supported operating-system/architecture target in a recorded clean environment. Run address, restore, synchronization, transfer, recovery and restricted-node tests on that target.
2. Record dependency versions, compiler/toolchain versions and runtime library requirements. The current Debian package installation follows repository versions and is not an exact reproducible dependency lock.
3. Retain `source/LICENSE` and applicable bundled dependency license notices in binary distributions. Checksums alone do not meet the license notice requirements.
4. Produce authenticated release signatures and publish the signing-key fingerprint separately. A checksum hosted beside a binary does not authenticate its publisher. Do not describe unsigned files as signed installers.
5. Implement desktop GUI and mobile applications using the wallet core, with encrypted local key storage, restoration, transaction confirmation, fee handling and correct network identity. Test loss/recovery, migration, lock state and mobile background synchronization. A website interface or remote wallet RPC service is not equivalent to a self-custody mobile wallet.
6. Use the owner's Apple and Google developer accounts only after building and testing real applications. Store account availability does not supply those applications or establish approval.

No end-user installer, mobile app, signing certificate, owner recovery phrase or production funding wallet is included in this source archive.
