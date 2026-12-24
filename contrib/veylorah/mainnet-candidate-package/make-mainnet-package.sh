#!/usr/bin/env bash
# FCMP++ ACTIVATING RELEASE — mainnet v17 at block 24000 (expected ~Fri 18 Dec 2026), v18 at 24720.
#
# Build the Veylorah FCMP++ MAINNET CANDIDATE package from a fresh production build of HEAD.
#   make-mainnet-package.sh <out_dir>
# The former <build_dir> <out_dir> form remains accepted, but the build directory is ignored.
# Produces <out_dir>.tar.gz for transfer and an adjacent SHA-256 publication aid. The archive
# digest must reach the operator through a separately authenticated channel before extraction.
# Refuses a public-testnet build, a QA build with overridden fork or privacy heights, a build whose
# mainnet activation is set, and any shipped executable that contains an AVX-512 instruction.
set -euo pipefail
CALLER_SRC="$(cd "$(dirname "$0")" && pwd)"
ORIGIN_REPO="$(cd "$CALLER_SRC/../../.." && pwd)"
case $# in
  1) OUT=$1 ;;
  2) echo "note: ignoring legacy build directory; rebuilding the committed source in a fresh worktree" >&2; OUT=$2 ;;
  *) echo "usage: $0 [legacy-build-dir] <out_dir>" >&2; exit 2 ;;
esac
source "$ORIGIN_REPO/contrib/veylorah/package-build-source.sh"
package_build_prepare mainnet-candidate "$ORIGIN_REPO"
B=$PACKAGE_BUILD_DIR
REPO=$PACKAGE_SOURCE_DIR
SRC="$REPO/contrib/veylorah/mainnet-candidate-package"
COMMIT=$PACKAGE_COMMIT
C="$B/CMakeCache.txt"
grep -q 'VEYLORAH_PUBLIC_FCMP_TESTNET:BOOL=OFF' "$C" || { echo "refused: not a production build (VEYLORAH_PUBLIC_FCMP_TESTNET must be OFF)"; exit 1; }
grep -q '^ARCH:[A-Z]*=x86-64$' "$C" || { echo "refused: ARCH must be x86-64"; exit 1; }
if grep -E '^CMAKE_(C|CXX)_FLAGS:STRING=.*VEYLORAH_TESTNET' "$C"; then echo "refused: QA height override in the build flags"; exit 1; fi
grep -q 'constexpr bool     mainnet_activation_set = true;' "$REPO/src/veylorah_upgrade_heights.h" || { echo "refused: the activating release needs mainnet_activation_set = true"; exit 1; }
grep -q 'constexpr uint64_t MAINNET_V17_HEIGHT     = 24000;' "$REPO/src/veylorah_upgrade_heights.h" || { echo "refused: MAINNET_V17_HEIGHT must be 24000"; exit 1; }
grep -q 'constexpr uint64_t MAINNET_V18_HEIGHT     = 24720;' "$REPO/src/veylorah_upgrade_heights.h" || { echo "refused: MAINNET_V18_HEIGHT must be 24720"; exit 1; }
EXES=(veylorahd veylorah-wallet-cli veylorah-wallet-rpc veylorah_release_check veylorah-blockchain-import veylorah-blockchain-export)

rm -rf "$OUT"; mkdir -p "$OUT"/{bin,libexec,lib,tools}
OUT="$(cd "$OUT" && pwd)"
for e in "${EXES[@]}"; do
  cp "$B/bin/$e" "$OUT/libexec/" && strip --strip-unneeded "$OUT/libexec/$e"
  cat > "$OUT/bin/$e" <<W
#!/bin/sh
# Portable wrapper: run the binary with the libraries shipped next to it (system glibc and OpenSSL).
D="\$(cd "\$(dirname "\$0")/.." && pwd)"
LD_LIBRARY_PATH="\$D/lib\${LD_LIBRARY_PATH:+:\$LD_LIBRARY_PATH}" exec "\$D/libexec/$e" "\$@"
W
  chmod +x "$OUT/bin/$e"
done
# Check the stripped Linux x86-64 artifacts before completing the candidate package.
python3 -B "$REPO/contrib/veylorah/checks/field-select-branch-scan-test.py"
python3 -B "$REPO/contrib/veylorah/checks/field-select-branch-scan.py" \
  "$OUT/libexec/veylorahd" "$OUT/libexec/veylorah-wallet-cli" "$OUT/libexec/veylorah-wallet-rpc"
# bundle shared libraries except the glibc core and OpenSSL (libssl/libcrypto 3 come from the system:
# same soname on Ubuntu 24.04 and 26.04). The bundled stock libsodium has CPUID-dispatched AVX-512 code;
# BUILD-INFO.txt lists the scan of every shipped file. Our executables must have 0 (checked below).
for e in "$OUT"/libexec/*; do ldd "$e"; done | awk '/=>/ {print $3}' | sort -u | while read -r l; do
  case "$(basename "$l")" in libc.so*|libm.so*|libresolv.so*|ld-linux*|libdl.so*|libpthread.so*|librt.so*|libssl.so*|libcrypto.so*) ;; *) cp -L "$l" "$OUT/lib/";; esac
done
cp "$REPO/contrib/veylorah/mainnet-replay/replay-mainnet.sh" "$REPO/contrib/veylorah/mainnet-replay/replay_compare.py" \
   "$REPO/contrib/veylorah/mainnet-replay/issuance.py" "$SRC/release-check.py" "$OUT/tools/"
cp "$REPO/mainnet/launch-manifest.json" "$OUT/tools/launch-manifest.json"
cp "$SRC/OPERATOR-GUIDE.md" "$SRC/README.md" "$SRC/RELEASE-CHECK.md" "$OUT/"

{ echo "FCMP++ ACTIVATING RELEASE — mainnet v17 at block 24000 (expected ~Fri 18 Dec 2026), v18 at 24720."
  echo
  echo "Source of the Veylorah FCMP++ mainnet candidate"
  echo "  repository:      github.com/Veylorahlab/veylorah (main)"
  echo "  commit:          $COMMIT"
  echo "  git tree:        $(cd "$REPO" && git rev-parse "HEAD^{tree}")"
  echo "  src/ tree:       $(cd "$REPO" && git rev-parse HEAD:src)"
  echo "  vendored crate:  external/monero-oxide-veylorah tree $(cd "$REPO" && git rev-parse HEAD:external/monero-oxide-veylorah) (monero-oxide 31c26d96)"
  echo "  launch manifest: mainnet/launch-manifest.json sha256 $(sha256sum "$REPO/mainnet/launch-manifest.json" | cut -c1-64)"
  echo "  submodules:      $(cd "$REPO" && git submodule status | awk '{gsub("^-","",$1); printf "%s %s; ", $2, $1}')"
  echo "  mainnet:         genesis a1046e796bf5dc06dbc64ec4b22f93808bceca1666a6df30ad033b367ae7ad9f; miner-privacy H 10000;"
  echo "                   v17/v18 24000 / 24720 (mainnet_activation_set = true)"
  echo "  Rebuild: make-mainnet-package.sh creates a private detached worktree at $COMMIT and builds daemon simplewallet wallet_rpc_server veylorah_release_check blockchain_import blockchain_export"
} > "$OUT/SOURCE-HASH.txt"

{ echo "# FCMP++ ACTIVATING RELEASE — mainnet v17 at block 24000 (expected ~Fri 18 Dec 2026), v18 at 24720."
  echo
  echo "# Veylorah frozen FCMP++ version (mainnet candidate)"
  echo
  echo "Owner decision (24 Nov 2026): Veylorah ships its **own frozen FCMP++/Carrot implementation**, based on this code. It does **not** follow later changes to upstream Monero's beta or final v0.19 consensus. Any later change to these components is a new Veylorah hard fork, decided by the owner."
  echo
  echo "| Component | Frozen at |"
  echo "|---|---|"
  echo "| Veylorah tree (this package) | commit \`$COMMIT\` |"
  echo "| Veylorah \`src/\` tree object | \`$(cd "$REPO" && git rev-parse HEAD:src)\` |"
  echo "| Upstream base | Monero \`v0.19.0.0-beta.3.1\`, commit \`d80596ad18110390b6ca97a77e29aba36f4644c9\` |"
  echo "| monero-oxide | rev \`31c26d96eaadbba910ffe3613ad8b4cf9c598a93\`, vendored as \`external/monero-oxide-veylorah\`; no Rust source changed; changes: workspace \`[patch.crates-io]\` redirects crypto-bigint to the in-tree \`external/crypto-bigint-veylorah\`, the fcmp++ \`multisig\` feature enables \`rand_chacha\`, test/RPC-tooling lockfile updates (rustls, rustls-webpki, webpki-roots, tokio); see \`VEYLORAH-FORK.md\` |"
  echo "| Rust library Cargo.lock (src/veylorah_rust) | sha256 \`$(sha256sum "$REPO/src/veylorah_rust/Cargo.lock" | cut -c1-64)\` |"
  echo "| Toolchain used | $(rustc --version), $(gcc --version | head -1) |"
  cat <<'TAIL'

**This release activates FCMP++/Carrot on mainnet:** genesis, the six-year funding allocations and the miner-privacy upgrade at block 10000 are those of the H = 10000 release. v17 (FCMP++/Carrot) activates at block 24000, expected around Fri 18 Dec 2026, and v18 (FCMP++ only) at block 24720. Every node, pool and wallet must run this release before block 24000.

**Owner decisions recorded (25 Nov 2026):** `FULL_REWARD_ZONE_V17 = 300000` (approved); wallet "two payments" (never mixes pre-v17 and Carrot inputs); full internal rename.

**Heights:** set from the live chain tip on 11 Dec 2026 after the security sign-off (issue #76): v17 = 24000, v18 = 24720 (v17 + 720).

**Still pending:** an independent review of the frozen FCMP++, Option A and FCMP++ multisig code, plus frozen known-answer vectors. Testing so far is the project's internal security review and testnet runs.
TAIL
} > "$OUT/FROZEN-FCMP.md"

GLIBC=$(for e in "$OUT"/libexec/* "$OUT"/lib/*; do objdump -T "$e" 2>/dev/null; done | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)
echo "$GLIBC" > "$OUT/REQUIRES-GLIBC"
avx512() { objdump -d --no-show-raw-insn "$1" 2>/dev/null | grep -cE '%zmm|%k[1-7]\b|\{%k[0-7]\}' || true; }
{ echo "FCMP++ ACTIVATING RELEASE — mainnet v17 at block 24000 (expected ~Fri 18 Dec 2026), v18 at 24720."
  echo
  echo "source-commit: $COMMIT"
  echo "build-source: fresh detached worktree at the source commit (external build directories are not accepted)"
  echo "build host: $(. /etc/os-release && echo "$PRETTY_NAME"), glibc $(ldd --version | head -1 | awk '{print $NF}')"
  echo "toolchain: $(gcc --version | head -1); $(cmake --version | head -1); $(rustc --version); $(ld --version | head -1)"
  echo "cmake: $(grep -E '^(CMAKE_BUILD_TYPE|ARCH|STATIC|BUILD_SHARED_LIBS|USE_DEVICE_TREZOR|USE_LTO|VEYLORAH_PUBLIC_FCMP_TESTNET|CMAKE_CXX_FLAGS|CMAKE_C_FLAGS):' "$C" | tr '\n' ' ')"
  echo "compile flags: -march=$(grep -o 'march=[a-z0-9-]*' "$B/compile_commands.json" | sort -u | cut -d= -f2 | tr '\n' ' ')($(grep -c '"command"' "$B/compile_commands.json") compile commands); Rust target CPU = rustc default (x86-64); Rust flags as recorded by the library build:"
  package_rust_build_record "$B"
  echo "layout: bin/ = wrappers, libexec/ = executables, lib/ = bundled shared libraries; system glibc and OpenSSL 3 (libssl.so.3, libcrypto.so.3)"
  echo "requires: Linux x86_64, $GLIBC or newer, libssl3 / libssl3t64 (OpenSSL 3)"
  echo "AVX-512 scan (objdump -d: %zmm registers or AVX-512 opmask use):"
  for e in "$OUT"/libexec/* "$OUT"/lib/*; do echo "  $(basename "$e"): $(avx512 "$e")"; done
  echo "GNU build-ids:"
  for e in "$OUT"/libexec/*; do echo "  $(basename "$e") $(readelf -n "$e" | awk '/Build ID/ {print $3}')"; done
} > "$OUT/BUILD-INFO.txt"
for e in "$OUT"/libexec/*; do
  n=$(avx512 "$e"); [ "$n" = 0 ] || { echo "refused: $e contains $n AVX-512 instructions"; exit 1; }
done
(cd "$OUT" && find bin libexec lib tools -type f | sort | xargs sha256sum > SHA256SUMS \
  && sha256sum SOURCE-HASH.txt FROZEN-FCMP.md BUILD-INFO.txt REQUIRES-GLIBC OPERATOR-GUIDE.md README.md RELEASE-CHECK.md >> SHA256SUMS)
ARCHIVE="${OUT}.tar.gz"
ARCHIVE_SUM_FILE="${ARCHIVE}.sha256"
rm -f -- "$ARCHIVE" "$ARCHIVE_SUM_FILE"
tar --create --gzip --file "$ARCHIVE" --directory "$(dirname "$OUT")" "$(basename "$OUT")"
ARCHIVE_SHA256=$(sha256sum < "$ARCHIVE" | cut -c1-64)
printf '%s  %s\n' "$ARCHIVE_SHA256" "$(basename "$ARCHIVE")" > "$ARCHIVE_SUM_FILE"

echo "mainnet candidate staging directory in $OUT (requires $GLIBC)"
echo "transferable candidate archive: $ARCHIVE"
echo "archive SHA-256: $ARCHIVE_SHA256"
echo "publication aid: $ARCHIVE_SUM_FILE"
echo "send the digest and the pre-extraction instructions in OPERATOR-GUIDE.md section 2"
echo "through a separately authenticated channel; the adjacent .sha256 file is not authentication"
