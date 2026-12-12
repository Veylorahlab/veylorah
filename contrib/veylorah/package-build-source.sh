#!/usr/bin/env bash
# Shared provenance boundary for the mainnet-candidate and public-testnet packages.
# Callers package only outputs built here from the immutable current commit; an
# existing build directory is never accepted as package input.

package_build_cleanup() {
  if [[ -n "${PACKAGE_SOURCE_DIR:-}" && -d "${PACKAGE_SOURCE_DIR:-}" ]]; then
    git -C "$PACKAGE_ORIGIN_REPO" worktree remove --force "$PACKAGE_SOURCE_DIR" >/dev/null 2>&1 || true
  fi
  if [[ -n "${PACKAGE_WORK_ROOT:-}" && -d "${PACKAGE_WORK_ROOT:-}" ]]; then
    rm -rf -- "$PACKAGE_WORK_ROOT"
  fi
}

package_build_prepare() {
  if (( $# != 2 )); then
    echo "internal error: package_build_prepare requires a profile and repository" >&2
    return 2
  fi

  local profile=$1
  PACKAGE_ORIGIN_REPO=$2
  local jobs=${BUILD_JOBS:-2}
  [[ $jobs =~ ^[1-9][0-9]*$ ]] || { echo "refused: BUILD_JOBS must be a positive integer" >&2; return 2; }

  PACKAGE_COMMIT=$(git -C "$PACKAGE_ORIGIN_REPO" rev-parse --verify 'HEAD^{commit}')
  [[ -z $(git -C "$PACKAGE_ORIGIN_REPO" status --porcelain --untracked-files=no) ]] || {
    echo "refused: source tree has uncommitted tracked changes" >&2
    return 1
  }

  PACKAGE_WORK_ROOT=$(mktemp -d "${TMPDIR:-/tmp}/veylorah-package-build.XXXXXXXX")
  PACKAGE_SOURCE_DIR="$PACKAGE_WORK_ROOT/source"
  PACKAGE_BUILD_DIR="$PACKAGE_WORK_ROOT/build"
  local cargo_home="$PACKAGE_WORK_ROOT/cargo-home"
  local build_home="$PACKAGE_WORK_ROOT/home"
  local build_tmp="$PACKAGE_WORK_ROOT/tmp"
  local original_home=${HOME:-/nonexistent}
  local rustup_home=${RUSTUP_HOME:-$original_home/.rustup}
  mkdir -m 700 "$cargo_home" "$build_home" "$build_tmp"
  trap package_build_cleanup EXIT

  git -C "$PACKAGE_ORIGIN_REPO" worktree add --detach "$PACKAGE_SOURCE_DIR" "$PACKAGE_COMMIT"
  git -C "$PACKAGE_SOURCE_DIR" submodule update --init --force --recursive

  local -a configure=(
    -S "$PACKAGE_SOURCE_DIR"
    -B "$PACKAGE_BUILD_DIR"
    -DARCH=x86-64
    -DCMAKE_BUILD_TYPE=Release
    -DBUILD_TESTS=OFF
    -DBUILD_GUI_DEPS=OFF
  )
  local -a targets=(daemon simplewallet wallet_rpc_server veylorah_release_check)
  case "$profile" in
    mainnet-candidate)
      configure+=(-DVEYLORAH_PUBLIC_FCMP_TESTNET=OFF)
      targets+=(blockchain_import blockchain_export)
      ;;
    public-testnet)
      configure+=(-DVEYLORAH_PUBLIC_FCMP_TESTNET=ON)
      ;;
    *)
      echo "internal error: unknown package build profile: $profile" >&2
      return 2
      ;;
  esac

  local source_date_epoch
  source_date_epoch=$(git -C "$PACKAGE_SOURCE_DIR" show -s --format=%ct "$PACKAGE_COMMIT")
  local -a clean_env=(
    env -i
    PATH="${PATH:-/usr/local/bin:/usr/bin:/bin}"
    HOME="$build_home"
    TMPDIR="$build_tmp"
    CARGO_HOME="$cargo_home"
    RUSTUP_HOME="$rustup_home"
    LC_ALL=C
    SOURCE_DATE_EPOCH="$source_date_epoch"
  )
  "${clean_env[@]}" cmake "${configure[@]}"
  "${clean_env[@]}" cmake --build "$PACKAGE_BUILD_DIR" \
      --target "${targets[@]}" --parallel "$jobs"

  [[ -z $(git -C "$PACKAGE_SOURCE_DIR" status --porcelain --untracked-files=all) ]] || {
    echo "refused: the build modified its immutable source worktree" >&2
    return 1
  }
  unset LD_LIBRARY_PATH LD_PRELOAD
}

# Print the record the Rust library's own build script wrote for this build, with the hash of the
# static library every shipped program links. Refuses a build tree with no record, with more than
# one, or whose record does not show a release build that keeps constant-time selections.
package_rust_build_record() {
  local build=$1 rust_dir record lib
  rust_dir="$build/src/fcmp_pp/fcmp_pp_rust"
  lib="$rust_dir/libfcmp_pp_rust.a"
  [[ -f $lib ]] || { echo "refused: $lib is missing" >&2; return 1; }
  # Cargo before 1.100 writes build-script output to build/<crate>-<hash>/out; 1.100 and later
  # write it to build/<crate>/<hash>/out. Accept either layout.
  mapfile -t record < <(find "$rust_dir" -type f -name veylorah-rust-build-record.txt \
    \( -path '*/release/build/fcmp_pp_rust-*/out/*' -o -path '*/release/build/fcmp_pp_rust/*/out/*' \) | sort)
  (( ${#record[@]} == 1 )) || {
    echo "refused: expected exactly one Rust build record, found ${#record[@]}" >&2
    return 1
  }
  grep -qx 'profile: release' "${record[0]}" || { echo "refused: the Rust library is not a release build" >&2; return 1; }
  grep -qx 'constant-time selections: kept as conditional moves' "${record[0]}" || {
    echo "refused: the Rust build record does not show constant-time selections kept" >&2
    return 1
  }
  sed 's/^/rust-build: /' "${record[0]}"
  echo "rust-build: libfcmp_pp_rust.a sha256 $(sha256sum "$lib" | cut -c1-64) (linked into every shipped program)"
}
