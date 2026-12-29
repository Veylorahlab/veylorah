#!/usr/bin/env bash
# Copyright (c) 2026, The Veylorah Project
#
# Post-quantum soundness kit: runs every check of the post-quantum payment proof and prints
# one PASS/FAIL table. See docs/pq-soundness-kit.md.
#
#   contrib/pq-soundness/run-all.sh quick     about 40 minutes on 2 cores
#   contrib/pq-soundness/run-all.sh full      many hours: both profiles, every byte, every
#                                             row, long fuzzing (the CI workflow splits it)
#
# Results go to pq-soundness-results/ in the repository root (or $PQKIT_OUT).
#
# Environment:
#   FUZZ_SECONDS   seconds of fuzzing per target (quick: 60, full: 28800)
#   FUZZ_JOBS      fuzzing processes per target (default 1)
#   PQKIT_SHARD    i/n: only every n-th unit of work of the sharded steps (CI)
#   SKIP           names of steps to leave out, separated by spaces
#
# Exit status: 0 if nothing failed, 1 if a check failed, 2 if a tool is missing.
export LC_ALL=C
set -u
# shellcheck disable=SC1091
. "$(dirname "$0")/lib.sh"

MODE="${1:-}"
case "$MODE" in
    quick) FUZZ_SECONDS="${FUZZ_SECONDS:-60}" ;;
    full) FUZZ_SECONDS="${FUZZ_SECONDS:-28800}" ;;
    *) sed -n '6,20p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
export PQKIT_MODE="$MODE"
SKIP=" ${SKIP:-} "
mkdir -p "$OUT"
SUMMARY="$OUT/summary.txt"
: > "$OUT/steps.tsv"
START=$(date +%s)

missing=0
need() { # need <what> <test command> <install hint>
    if ! eval "$2" >/dev/null 2>&1; then say "MISSING: $1. Install with: $3"; missing=1; fi
}
say "== prerequisites"
need "Rust 1.85 or later (cargo)" "cargo --version" "curl https://sh.rustup.rs -sSf | sh"
need "Python 3" "python3 --version" "sudo apt-get install -y python3"
need "a C compiler" "cc --version" "sudo apt-get install -y build-essential"
HAVE_FUZZ=1
if [ "$MODE" = full ] && [ "${SKIP#* fuzz }" = "$SKIP" ]; then
    need "cargo-fuzz" "cargo fuzz --version" "cargo install --locked cargo-fuzz"
else
    cargo fuzz --version >/dev/null 2>&1 || { say "cargo-fuzz not installed: the fuzz step is skipped (cargo install --locked cargo-fuzz)"; HAVE_FUZZ=0; }
fi
[ "$missing" -eq 0 ] || exit 2

COMMIT=$(git -C "$REPO" rev-parse HEAD 2>/dev/null || echo unknown)
DIRTY=$(git -C "$REPO" status --porcelain 2>/dev/null | grep -v '^??' | head -n 1)
{
    echo "Post-quantum soundness kit, mode: $MODE"
    echo "commit:  $COMMIT${DIRTY:+ (with local changes)}"
    echo "date:    $(date -u '+%Y-%m-%d %H:%M UTC')"
    echo "rustc:   $(rustc --version)"
    echo "machine: $(nproc) cores, $(awk '/MemTotal/ {printf "%.1f GB", $2/1048576}' /proc/meminfo) memory, $(uname -sm)"
    echo "shard:   ${PQKIT_SHARD:-all}"
} | tee "$SUMMARY"

# step <name> <description> <command...>: output in $OUT/<name>.log; 0 PASS, 3 SKIP, else FAIL.
step() {
    local name="$1" desc="$2"; shift 2
    case "$SKIP" in *" $name "*) row "$name" SKIP 0 "$desc" "left out by SKIP"; return 0 ;; esac
    say; say "== $name: $desc"
    local t0 rc; t0=$(date +%s)
    "$@" > "$OUT/$name.log" 2>&1
    rc=$?
    local dt=$(( $(date +%s) - t0 ))
    local detail; detail=$(grep -a -E '^(KIT-RESULT|DETAIL) ' "$OUT/$name.log" | tail -n 1 | sed -E 's/^(KIT-RESULT|DETAIL) //')
    [ -z "$detail" ] && detail=$(grep -a -v '^ *$' "$OUT/$name.log" | tail -n 1 | cut -c1-200)
    case $rc in
        0) row "$name" PASS "$dt" "$desc" "$detail" ;;
        3) row "$name" SKIP "$dt" "$desc" "$(tail -n 1 "$OUT/$name.log")" ;;
        *) row "$name" FAIL "$dt" "$desc" "$detail"
           say "   FAILED; from $OUT/$name.log:"
           grep -a -E 'KIT-MISSED|PANIC-PATH|FAIL|panicked|DIFFERENT|error' "$OUT/$name.log" | head -n 20 | sed 's/^/      /'
           tail -n 6 "$OUT/$name.log" | sed 's/^/      /' ;;
    esac
}
row() {
    printf '%s\t%s\t%s\t%s\t%s\n' "$1" "$2" "$3" "$4" "$5" >> "$OUT/steps.tsv"
    say "   $2 (${3}s) $5"
}

build_all() {
    (cd "$CRATE" && CARGO_TARGET_DIR="$KIT_TARGET/crate" cargo test --release --locked --features prover --no-run) || return 1
    (cd "$CRATE" && CARGO_TARGET_DIR="$KIT_TARGET/crate" cargo test --release --locked --no-run) || return 1
    (cd "$KIT_DIR/harness" && CARGO_TARGET_DIR="$KIT_TARGET/harness" cargo build --release --locked) || return 1
    echo "DETAIL verifier crate tests (with and without the prover), kit tests, pq-verdict"
}
existing_suite() {
    (cd "$CRATE" && CARGO_TARGET_DIR="$KIT_TARGET/crate" cargo test --release --locked) || return 1
    if [ "$MODE" = full ]; then
        (cd "$CRATE" && CARGO_TARGET_DIR="$KIT_TARGET/crate" cargo test --release --locked -- --ignored every_bit) || return 1
        echo "DETAIL the crate's own tests, and every bit of one A8 frame (393,216 verifications)"
    else
        echo "DETAIL the crate's own verifier tests (full mode adds every bit of one frame)"
    fi
}
security() {
    kit_test params::kit_security_params || return 1
    python3 "$KIT_DIR/security_params.py" "$OUT/security-params.json" --json "$OUT/security.json"
}
plonky3() {
    curl -fsS -m 20 -o /dev/null -A "pq-soundness-kit (https://crates.io/policies)" https://crates.io/api/v1/crates/p3-uni-stark 2>/dev/null \
        || { echo "no network access to crates.io"; return 3; }
    "$KIT_DIR/plonky3_pin.sh"
}
fuzzing() {
    FUZZ_JOBS="${FUZZ_JOBS:-1}" "$KIT_DIR/fuzz.sh" "$FUZZ_SECONDS" || return 1
    echo "DETAIL $(awk 'NR>1 {printf "%s: %s runs, %s crashes; ", $1, $2, $4}' "$OUT/fuzz/summary.txt")nothing forged accepted"
}

step build "build the verifier crate, the kit's tests and pq-verdict" build_all
if [ "$(awk -F'\t' '$1=="build" {print $2}' "$OUT/steps.tsv")" != PASS ]; then
    say "The build failed; nothing else can run. See $OUT/build.log"; exit 1
fi
step existing-suite "the verifier crate's own tests" existing_suite
step honest "0. the kit's witnesses are the wallet's; honest proofs verify" kit_test kit_honest_witnesses
step trace-mutation "1. every cell of three real witnesses changed four ways" kit_test mutation::kit_trace_mutation
step local-uniqueness "1. second witness: no free direction of constrained cells" kit_test mutation::kit_local_uniqueness
step second-witness "1. second witness: pairs of cells changed together" kit_test mutation::kit_second_witness
step constraint-removal "1. constraint removal: variants with one constraint removed are caught" kit_test mutation::kit_constraint_removal
step mutated-proofs "1. changed witnesses proven and checked by the real verifier" kit_test mutation::kit_mutated_proofs
step forgery-proofs "3. forged payments, one invalid element each, really proven" kit_test forgery::kit_forgery_proofs
step forgery-frames "3. saved frames with one element changed or misplaced" kit_test forgery::kit_forgery_frames
step withdrawal "3. withdrawal descriptor mismatch" kit_test forgery::kit_forgery_withdrawal
step binding-bytes "2. every byte of every field and of the proof" kit_test binding::kit_binding_bytes
step binding-words "2. every proof word changed and re-encoded" kit_test binding::kit_binding_words
step binding-splice "2. parts of one valid proof inside another" kit_test binding::kit_binding_splice
step binding-cross "2. every frame under every network tag and profile" kit_test binding::kit_binding_cross
step proof-shapes "4. proofs of the wrong shape (panic paths)" kit_test shapes::kit_proof_shapes
step zk-structure "ZK. hiding switched on in every frame" kit_test zk::kit_zk_structure
step zk-sanity "ZK. sanity test of fresh proofs (not a proof of ZK)" kit_test zk::kit_zk_sanity
step security "1. soundness bits recomputed from the parameters" security
step plonky3 "5. the pinned proof library and its nearest release" plonky3
if [ "$HAVE_FUZZ" -eq 1 ]; then
    step fuzz "4. fuzzing, ${FUZZ_SECONDS}s per target" fuzzing
else
    row fuzz SKIP 0 "4. fuzzing" "cargo-fuzz is not installed"
fi
step determinism "4. same verdicts across builds, threads, order, stack and memory" "$KIT_DIR/determinism.sh"

{
    echo
    printf '%-19s %-6s %7s  %s\n' "step" "result" "seconds" "what"
    printf '%-19s %-6s %7s  %s\n' "-------------------" "------" "-------" "----"
    while IFS=$'\t' read -r name result secs desc detail; do
        printf '%-19s %-6s %7s  %s\n' "$name" "$result" "$secs" "$desc"
        [ -n "$detail" ] && printf '%-19s %-6s %7s    %s\n' "" "" "" "$detail"
    done < "$OUT/steps.tsv"
    echo
    fails=$(awk -F'\t' '$2=="FAIL"' "$OUT/steps.tsv" | wc -l)
    skips=$(awk -F'\t' '$2=="SKIP"' "$OUT/steps.tsv" | wc -l)
    passes=$(awk -F'\t' '$2=="PASS"' "$OUT/steps.tsv" | wc -l)
    echo "passed $passes, failed $fails, skipped $skips, in $(( ($(date +%s) - START) / 60 )) minutes"
    if [ "$fails" -ne 0 ]; then echo "RESULT: FAIL"; elif [ "$skips" -gt 0 ]; then echo "RESULT: PASS ($skips skipped)"; else echo "RESULT: PASS"; fi
    echo
    echo "A PASS means these checks found no hole. It does not prove there is none."
} | tee -a "$SUMMARY"
say "Results: $OUT (summary.txt, one log per step)"
[ "$(awk -F'\t' '$2=="FAIL"' "$OUT/steps.tsv" | wc -l)" -eq 0 ]
