#!/usr/bin/env bash
# Stage the cross-built executables into the release layout (bin/, tools/, build records).
#   stage_release.sh <host-triple> <platform-name> <source-dir> <out-dir>
# Runs inside the build container; the native job later signs (macOS), checksums and archives.
set -euo pipefail
HOST=$1; PLAT=$2; SRC=$(cd "$3" && pwd); OUT=$4
NAME="veylorah-v17-24000-$PLAT"
B="$SRC/build/$HOST/release"
EXT=""; [[ $HOST == *mingw32 ]] && EXT=".exe"
EXES=(veylorahd veylorah-wallet-cli veylorah-wallet-rpc veylorah_release_check veylorah-blockchain-import veylorah-blockchain-export)
D="$OUT/$NAME"
rm -rf "$D"; mkdir -p "$D/bin" "$D/tools"
for e in "${EXES[@]}"; do cp "$B/bin/$e$EXT" "$D/bin/"; done
cp "$SRC/contrib/veylorah/mainnet-candidate-package/release-check.py" "$D/tools/"
cp "$SRC/mainnet/launch-manifest.json" "$D/tools/"
cp "$SRC/LICENSE" "$D/LICENSE"

# --- inspect imports / AVX-512 -------------------------------------------------------------
case $HOST in
  *mingw32) OBJDUMP=x86_64-w64-mingw32-objdump ;;
  x86_64-apple-darwin) OBJDUMP=llvm-objdump ;;
  *) OBJDUMP="" ;;
esac
avx512() {
  if [[ $HOST == arm64-* ]]; then echo n/a; return; fi
  $OBJDUMP -d --no-show-raw-insn "$1" 2>/dev/null | grep -cE '%zmm|%k[1-7]\b|\{%k[0-7]\}' || true
}
if [[ $HOST == *mingw32 ]]; then
  # Any non-system DLL an executable imports (mingw runtime) is bundled next to it.
  need=$(for e in "$D"/bin/*.exe; do $OBJDUMP -p "$e" | awk '/DLL Name:/ {print $3}'; done | sort -uf)
  for dll in $need; do
    case "${dll,,}" in
      lib*.dll)
        f=$(find /usr/lib/gcc/x86_64-w64-mingw32 /usr/x86_64-w64-mingw32 -iname "$dll" 2>/dev/null | head -1)
        [[ -n $f ]] || { echo "missing runtime DLL $dll" >&2; exit 1; }
        cp "$f" "$D/bin/"; echo "bundled $dll from $f" ;;
    esac
  done
fi

COMMIT=$(git -C "$SRC" rev-parse HEAD)
{
  echo "Veylorah FCMP++ mainnet release, v17 at block 24000, v18 at 24720 -- $PLAT build"
  echo
  echo "source-commit: $COMMIT"
  echo "source-tag:    v0.19.0.0-fcmp24000"
  echo "git tree:      $(git -C "$SRC" rev-parse 'HEAD^{tree}')"
  echo "src/ tree:     $(git -C "$SRC" rev-parse HEAD:src)"
  echo "launch manifest sha256: $(sha256sum "$SRC/mainnet/launch-manifest.json" | cut -c1-64)"
  echo "fcmp_pp Cargo.lock sha256: $(sha256sum "$SRC/src/fcmp_pp/fcmp_pp_rust/Cargo.lock" | cut -c1-64)"
  echo "submodules: $(git -C "$SRC" submodule status | awk '{gsub("^[-+ ]","",$1); printf "%s %s; ", $2, $1}')"
} > "$D/SOURCE-HASH.txt"

{
  echo "Veylorah FCMP++ mainnet release -- $PLAT build record"
  echo
  echo "source-commit: $COMMIT"
  echo "build host: $(. /etc/os-release && echo "$PRETTY_NAME") (cross-build with the repository's depends system, host $HOST)"
  echo "compiler: $(${HOST}-g++ --version 2>/dev/null | head -1 || true)$([[ $HOST == *apple* ]] && clang --version | head -1)"
  echo "cmake: $(cmake --version | head -1); rustc: $(rustc --version); cargo: $(cargo --version)"
  echo "cmake cache: $(grep -E '^(CMAKE_BUILD_TYPE|ARCH|STATIC|BUILD_SHARED_LIBS|USE_DEVICE_TREZOR|VEYLORAH_PUBLIC_FCMP_TESTNET|CMAKE_OSX_DEPLOYMENT_TARGET):' "$B/CMakeCache.txt" | tr '\n' ' ')"
  echo "linking: all third-party libraries are static (depends); no -march flag (ARCH=default)"
  lib=$(find "$B" -name libfcmp_pp_rust.a | head -1)
  [[ -n $lib ]] && echo "libfcmp_pp_rust.a sha256 $(sha256sum "$lib" | cut -c1-64) (linked into every shipped program)"
  echo "Rust flags in the library build: -C llvm-args=-x86-cmov-converter=false (src/fcmp_pp/fcmp_pp_rust/.cargo/config.toml)"
  echo "AVX-512 scan (objdump -d: %zmm registers or AVX-512 opmask use; n/a on arm64):"
  for e in "$D"/bin/*"$EXT"; do [[ $e == *.dll ]] && continue; echo "  $(basename "$e"): $(avx512 "$e")"; done
  if [[ $HOST == *mingw32 ]]; then
    echo "DLL imports (all must be Windows system DLLs or bundled in bin/):"
    for e in "$D"/bin/*.exe; do echo "  $(basename "$e"): $($OBJDUMP -p "$e" | awk '/DLL Name:/ {printf "%s ", $3}')"; done
  fi
} > "$D/BUILD-INFO.txt"
cat "$D/BUILD-INFO.txt"
