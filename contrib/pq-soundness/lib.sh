# Copyright (c) 2026, The Veylorah Project
#
# Shared by the post-quantum soundness kit's scripts. Source it; do not run it.
# shellcheck shell=bash disable=SC2034

export LC_ALL=C
KIT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "$KIT_DIR/../.." && pwd)"
CRATE="$REPO/src/pq/pq_rust"
OUT="${PQKIT_OUT:-$REPO/pq-soundness-results}"
export PQKIT_OUT="$OUT"
# Build directories of their own, so that the node's builds are not disturbed.
KIT_TARGET="${PQKIT_TARGET:-$REPO/target/pq-soundness}"

have_nightly() {
    rustup toolchain list 2>/dev/null | grep -q '^nightly'
}

say() { printf '%s\n' "$*"; }

# kit_test <name>: one Rust test of the kit (src/pq/pq_rust, feature "prover", release).
kit_test() {
    (cd "$CRATE" && CARGO_TARGET_DIR="$KIT_TARGET/crate" \
        cargo test --release --locked --features prover --lib "prover::soundness_kit::$1" -- --ignored --exact --nocapture)
}
