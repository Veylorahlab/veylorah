#!/usr/bin/env bash
# Build the portable public-testnet package from a fresh VEYLORAH_PUBLIC_FCMP_TESTNET=ON build of HEAD.
#   make-package.sh <out_dir>
# The former <build_dir> <out_dir> form remains accepted, but the build directory is ignored.
set -euo pipefail
CALLER_SRC="$(cd "$(dirname "$0")" && pwd)"
ORIGIN_REPO="$(cd "$CALLER_SRC/../../.." && pwd)"
case $# in
  1) OUT=$1 ;;
  2) echo "note: ignoring legacy build directory; rebuilding the committed source in a fresh worktree" >&2; OUT=$2 ;;
  *) echo "usage: $0 [legacy-build-dir] <out_dir>" >&2; exit 2 ;;
esac
source "$ORIGIN_REPO/contrib/veylorah/package-build-source.sh"
package_build_prepare public-testnet "$ORIGIN_REPO"
B=$PACKAGE_BUILD_DIR
REPO=$PACKAGE_SOURCE_DIR
SRC="$REPO/contrib/veylorah/public-testnet"
COMMIT=$PACKAGE_COMMIT
grep -q 'VEYLORAH_PUBLIC_FCMP_TESTNET:BOOL=ON' "$B/CMakeCache.txt" || { echo "not a public-testnet build"; exit 1; }
rm -rf "$OUT"; mkdir -p "$OUT"/{bin,libexec,lib}
for e in veylorahd veylorah-wallet-cli veylorah-wallet-rpc veylorah_release_check; do
  cp "$B/bin/$e" "$OUT/libexec/" && strip --strip-unneeded "$OUT/libexec/$e"
  cat > "$OUT/bin/$e" <<W
#!/bin/sh
# Portable wrapper: use the libraries shipped next to the binary.
D="\$(cd "\$(dirname "\$0")/.." && pwd)"
LD_LIBRARY_PATH="\$D/lib\${LD_LIBRARY_PATH:+:\$LD_LIBRARY_PATH}" exec "\$D/libexec/$e" "\$@"
W
  chmod +x "$OUT/bin/$e"
done
# bundle every shared library except the glibc core (libc, libm, libresolv, ld-linux, libdl, libpthread, librt)
for e in "$OUT"/libexec/*; do ldd "$e"; done | awk '/=>/ {print $3}' | sort -u | while read -r l; do
  case "$(basename "$l")" in libc.so*|libm.so*|libresolv.so*|ld-linux*|libdl.so*|libpthread.so*|librt.so*) ;; *) cp -L "$l" "$OUT/lib/";; esac
done
# Refuse to package programs whose field arithmetic selects a reduction constant by branching.
python3 "$REPO/contrib/veylorah/checks/field-select-branch-scan-test.py"
python3 "$REPO/contrib/veylorah/checks/field-select-branch-scan.py" \
  "$OUT/libexec/veylorahd" "$OUT/libexec/veylorah-wallet-cli" "$OUT/libexec/veylorah-wallet-rpc"
cp "$SRC/deploy-testnet.sh" "$SRC/check-testnet.sh" "$SRC/uninstall-testnet.sh" "$SRC/faucet-setup.sh" "$SRC/faucet.py" "$SRC/verify-external.sh" "$SRC/README-TESTNET.md" "$OUT/"
mkdir -p "$OUT/xmrig"
cp "$SRC/../xmrig-rx2-light/0001-RandomX-x86-JIT-apply-the-RandomX-v2-prefetch-tweak-.patch" "$SRC/XMRIG-LIGHT-MODE.md" "$OUT/xmrig/"
echo "$COMMIT" > "$OUT/SOURCE-COMMIT"
echo "fcmp-public-testnet-${COMMIT:0:12}" > "$OUT/VERSION"
{ echo "source-commit: $COMMIT"
  echo "build-source: fresh detached worktree at the source commit (external build directories are not accepted)"
  echo "arch: $(grep '^ARCH:' "$B/CMakeCache.txt" | cut -d= -f2) (CMake ARCH; C/C++ -march=$(grep -o 'march=[a-z0-9-]*' "$B/compile_commands.json" | sort -u | cut -d= -f2 | tr '\n' ' '))"
  echo "extra-isa-flags: $(grep -o '\-maes\|-mavx[0-9a-z]*\|-mssse3' "$B/compile_commands.json" | sort | uniq -c | tr '\n' ' ') (-mavx2/-mssse3 only on RandomX argon2 files selected at runtime; AES selected at runtime)"
  echo "rust: $(rustc --version); RUSTFLAGS=-C llvm-args=-x86-cmov-converter=false (set by the build); target-cpu = rustc default (x86-64)"
  echo "field-select-branch-scan: passed for veylorahd, veylorah-wallet-cli, veylorah-wallet-rpc"
  echo "public-testnet: VEYLORAH_PUBLIC_FCMP_TESTNET=ON (H=60, v17=120, v18=140)"
  for e in "$OUT"/libexec/* "$OUT"/lib/*; do
    n=$(objdump -d --no-show-raw-insn "$e" 2>/dev/null | grep -cE '%zmm|%k[1-7]\b|\{%k[0-7]\}' || true)
    echo "avx512-scan (this package): $(basename "$e") $n"
  done
  [ -f "$SRC/../testnet-final/evidence/portability.txt" ] && sed "s/^/portability (evidence of the earlier fe61c4e build; same configuration): /" "$SRC/../testnet-final/evidence/portability.txt"
} > "$OUT/BUILD-INFO"
{ cat <<HDR
# Veylorah frozen FCMP++ version

Owner decision (24 Nov 2026): Veylorah ships its **own frozen FCMP++/Carrot implementation**, based on this code.
It does **not** follow later changes to upstream Monero's beta or final v0.19 consensus.
Any later change to these components is a new Veylorah hard fork, decided by the owner.

| Component | Frozen at |
|---|---|
HDR
  echo "| Veylorah tree (this package) | commit \`$COMMIT\` |"
  echo "| Veylorah \`src/\` tree object | \`$(cd "$REPO" && git rev-parse HEAD:src)\` |"
  echo "| Upstream base | Monero \`v0.19.0.0-beta.3.1\`, commit \`d80596ad18110390b6ca97a77e29aba36f4644c9\` |"
  echo "| monero-oxide (FCMP++, Generalized Bulletproofs, divisors, helioselene, ed25519, FROST SA/L) | rev \`31c26d96eaadbba910ffe3613ad8b4cf9c598a93\`, vendored as \`external/monero-oxide-veylorah\` (tree \`$(cd "$REPO" && git rev-parse HEAD:external/monero-oxide-veylorah)\`); only change: the fcmp++ \`multisig\` feature enables \`rand_chacha\` |"
  echo "| crypto-bigint patch | kayabaNerve/crypto-bigint branch c-repr, commit \`$(grep -A3 'name = "crypto-bigint"' "$REPO/src/fcmp_pp/fcmp_pp_rust/Cargo.lock" | grep -o '#[0-9a-f]*' | head -1 | tr -d '#')\` |"
  echo "| fcmp_pp_rust Cargo.lock | sha256 \`$(sha256sum "$REPO/src/fcmp_pp/fcmp_pp_rust/Cargo.lock" | cut -c1-64)\` (\`cargo build --locked\`) |"
  echo "| Submodules | $(cd "$REPO" && git submodule status | awk '{gsub("^-","",$1); printf "%s %s; ", $2, substr($1,1,12)}') |"
  echo "| Toolchain used | $(rustc --version), $(gcc --version | head -1) |"
  cat <<'TAIL'

**Owner decisions recorded in this tree (25 Nov 2026):**
- `FULL_REWARD_ZONE_V17` = **300000** bytes, owner-approved (`VEYLORAH_FULL_REWARD_ZONE_V17_OWNER_APPROVED = 1`; `docs/veylorah/DECISION-FULL-REWARD-ZONE-V17.md`).
- Wallet: **two payments**. A wallet never spends pre-v17 and Carrot outputs in one transaction; when no single group can pay, the payment is sent as one transaction per group (one confirmation), and `sweep_all` sweeps each group separately.
- Full internal rename to Veylorah (wallet files, consensus byte strings and external names unchanged).

**Still open before mainnet activation:**
- Mainnet v17/v18 heights: target v17 ≈ 18300 (~Thu 10 Dec 2026 ~14:00 UTC), v18 = v17 + 720. They are re-estimated from the live tip at testnet sign-off (~Mon 7 Dec 2026) and only then set (`src/veylorah_upgrade_heights.h`; today `mainnet_activation_set = false`, so mainnet keeps the v16 rules).
- An independent review of the frozen Option A, FCMP++ and FCMP++ multisig code, plus frozen known-answer vectors. Not done: all testing so far is Veylorah internal engineering.

Included: FCMP++ multisig for legacy-format multisig accounts (FROST SA/L). Not supported: hardware wallets.
TAIL
} > "$OUT/FROZEN-FCMP.md"
GLIBC=$(for e in "$OUT"/libexec/* "$OUT"/lib/*; do objdump -T "$e" 2>/dev/null; done | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)
echo "$GLIBC" > "$OUT/REQUIRES-GLIBC"
(cd "$OUT" && find bin libexec lib -type f -o -type l | sort | xargs sha256sum > SHA256SUMS && sha256sum BUILD-INFO FROZEN-FCMP.md deploy-testnet.sh check-testnet.sh uninstall-testnet.sh faucet-setup.sh faucet.py verify-external.sh README-TESTNET.md SOURCE-COMMIT VERSION REQUIRES-GLIBC xmrig/* >> SHA256SUMS)
# The value an operator must get from outside the package and pass to deploy-testnet.sh.
SUMS_SHA256=$(sha256sum "$OUT/SHA256SUMS" | cut -c1-64)
echo "$SUMS_SHA256" > "${OUT%/}.SHA256SUMS.sha256"
echo "package in $OUT (requires $GLIBC)"
echo "publish with the release, NOT inside the package:"
echo "  --package-sums-sha256 $SUMS_SHA256   (also written to ${OUT%/}.SHA256SUMS.sha256)"
