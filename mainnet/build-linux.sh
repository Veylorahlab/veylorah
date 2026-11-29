#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mode=development
case "${1:-}" in
  '') ;;
  --production) mode=production ;;
  --help|-h)
    printf '%s\n' 'Usage: mainnet/build-linux.sh [--production]' 'Default: development/offline-wallet build, not a verified production release.'
    exit 0 ;;
  *) printf '%s\n' 'Unknown build option. Use --help.' >&2; exit 2 ;;
esac
if (( $# > 1 )); then printf '%s\n' 'Too many arguments.' >&2; exit 2; fi
if [[ ! ${BUILD_JOBS:-2} =~ ^[1-9][0-9]*$ ]]; then
  printf '%s\n' 'BUILD_JOBS must be a positive integer.' >&2; exit 2
fi
# A failed/reconfigured build must not retain an earlier production checksum file.
mkdir -p build/release/bin
rm -f build/release/bin/SHA256SUMS build/release/bin/SHA256SUMS.tmp build/release/bin/SHA256SUMS.development build/release/bin/SHA256SUMS.development.tmp build/release/bin/BUILD-MODE.txt
if [[ $mode == production ]]; then
  python3 mainnet/verify-release.py --source-only
fi
cmake -S . -B build/release -DARCH=default -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=OFF -DBUILD_GUI_DEPS=OFF
cmake --build build/release --target daemon simplewallet wallet_rpc_server veylorah_release_check -j "${BUILD_JOBS:-2}"
if [[ $mode == production ]]; then
  python3 mainnet/verify-release.py --binary build/release/bin/veylorah_release_check
  sums=SHA256SUMS
  printf '%s\n' 'Production identity verified. This is not security certification or a signed release.' > build/release/bin/BUILD-MODE.txt
else
  sums=SHA256SUMS.development
  printf '%s\n' 'Development/offline-wallet build. Production identity has NOT been verified. Do not distribute as a production release.' > build/release/bin/BUILD-MODE.txt
fi
# Hash only the explicitly built targets, not stale binaries from earlier builds.
(cd build/release/bin && sha256sum veylorahd veylorah-wallet-cli veylorah-wallet-rpc veylorah_release_check BUILD-MODE.txt > "$sums.tmp" && mv "$sums.tmp" "$sums")
printf '%s\n' "Build complete: $mode. See build/release/bin/BUILD-MODE.txt."
