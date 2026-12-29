#!/usr/bin/env bash
# Copyright (c) 2026, The Veylorah Project
#
# Fuzzes the post-quantum payment verifier with cargo-fuzz (libFuzzer, address sanitizer).
#
#   contrib/pq-soundness/fuzz.sh [seconds per target] [target ...]
#
# Targets (contrib/pq-soundness/fuzz/fuzz_targets):
#   frame_decode      the proof decoder on arbitrary proof bytes under a real header
#   verify_arbitrary  the verifier on arbitrary bytes
#   verify_mutated    the verifier on the honest A8 or A9 frame with edits applied
#
# A target fails on any panic (also one the verifier would catch), on an internal error, on
# a sanitizer report, or if anything but the honest frame is accepted. Findings are kept in
# fuzz/artifacts/<target>/, corpora in fuzz/corpus/<target>/ (replayed by determinism.sh).
#
# FUZZ_JOBS=<n> runs n fuzzing processes per target (default 1).
export LC_ALL=C
set -u
# shellcheck disable=SC1091
. "$(dirname "$0")/lib.sh"

SECONDS_EACH="${1:-60}"
shift 2>/dev/null || true
TARGETS=("$@")
[ ${#TARGETS[@]} -eq 0 ] && TARGETS=(frame_decode verify_arbitrary verify_mutated)
JOBS="${FUZZ_JOBS:-1}"
LOGS="$OUT/fuzz"
mkdir -p "$LOGS"

if ! cargo fuzz --version >/dev/null 2>&1; then
    say "cargo-fuzz is missing. Install it with:"
    say "    cargo install --locked cargo-fuzz"
    exit 2
fi
if have_nightly; then
    FUZZ=(cargo +nightly fuzz)
else
    say "note: no nightly Rust toolchain; using the stable compiler with RUSTC_BOOTSTRAP=1."
    export RUSTC_BOOTSTRAP=1
    FUZZ=(cargo fuzz)
fi
FZ="$KIT_DIR/fuzz"
export CARGO_TARGET_DIR="$KIT_TARGET/fuzz"
cd "$KIT_DIR" || exit 2

say "== building the fuzz targets"
"${FUZZ[@]}" build --fuzz-dir "$FZ" 2>&1 | tail -n 3
[ "${PIPESTATUS[0]}" -eq 0 ] || { say "build failed"; exit 2; }

status=0
printf '%s\n' "target executions seconds crashes result" > "$LOGS/summary.txt"
for t in "${TARGETS[@]}"; do
    corpus="$FZ/corpus/$t"
    mkdir -p "$corpus" "$FZ/artifacts/$t"
    # Seeds: the honest frames in each target's input format.
    case "$t" in
        verify_arbitrary)
            { printf '\x80'; cat "$REPO/tests/data/pq/mainnet.a8"; } > "$corpus/seed-honest-a8-shaped"
            { printf '\x00'; cat "$REPO/tests/data/pq/mainnet.a8"; } > "$corpus/seed-honest-a8-raw"
            maxlen=50000 ;;
        verify_mutated)
            printf '\x00\x00\x10\x00\x01' > "$corpus/seed-one-edit"
            printf '\x01\x02\x20\x80\x07' > "$corpus/seed-a9-insert"
            # regression: a set byte in the length prefix followed by a delete (a kit bug, not
            # the verifier's, found by the first complete run)
            printf '\x02\xe0\x79\x0d\x05\x05\x05\x05\x05\x05\x05\x05\x05\x05\x05\xaa\xaa\xaa\xaa\xaa\xaa\xaa\xaa\xaa\xaa\xaa\xaa\xaa\xaa\xff\x05\x41' > "$corpus/seed-regression-prefix-delete"
            maxlen=257 ;;
        frame_decode)
            n=$(od -An -tu4 -j2584 -N4 "$REPO/tests/data/pq/mainnet.a8" | tr -d ' ')
            tail -c +2589 "$REPO/tests/data/pq/mainnet.a8" | head -c "$n" > "$corpus/seed-honest-proof"
            maxlen=47000 ;;
        *) maxlen=50000 ;;
    esac
    before=$(find "$FZ/artifacts/$t" -type f | wc -l)
    say "== fuzzing $t for ${SECONDS_EACH}s"
    extra=()
    [ "$JOBS" -gt 1 ] && extra=(-fork="$JOBS" -ignore_crashes=0)
    "${FUZZ[@]}" run --fuzz-dir "$FZ" "$t" "$corpus" -- \
        -max_total_time="$SECONDS_EACH" -max_len="$maxlen" -timeout=60 \
        -rss_limit_mb=4096 -print_final_stats=1 -artifact_prefix="$FZ/artifacts/$t/" "${extra[@]}" \
        > "$LOGS/$t.log" 2>&1
    rc=$?
    after=$(find "$FZ/artifacts/$t" -type f | wc -l)
    execs=$(grep -a -o 'stat::number_of_executed_units: *[0-9]*' "$LOGS/$t.log" | grep -o '[0-9]*$' | awk '{s+=$1} END {print s+0}')
    [ "${execs:-0}" -eq 0 ] && execs=$(grep -a -o '^#[0-9]*' "$LOGS/$t.log" | tr -d '#' | sort -n | tail -n 1)
    crashes=$((after - before))
    if [ "$rc" -eq 0 ] && [ "$crashes" -eq 0 ]; then
        result=PASS
    else
        result=FAIL
        status=1
        say "   $t FAILED (exit $rc, $crashes new finding(s)); last lines of $LOGS/$t.log:"
        tail -n 25 "$LOGS/$t.log" | sed 's/^/      /'
    fi
    printf '%s %s %s %s %s\n' "$t" "${execs:-0}" "$SECONDS_EACH" "$crashes" "$result" >> "$LOGS/summary.txt"
    say "   $t: ${execs:-0} executions, $crashes finding(s): $result"
done
say
column -t "$LOGS/summary.txt" 2>/dev/null || cat "$LOGS/summary.txt"
exit $status
