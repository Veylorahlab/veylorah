#!/usr/bin/env bash
# Copyright (c) 2026, The Veylorah Project
#
# Portability and determinism of the post-quantum payment verifier (docs/pq-soundness-kit.md,
# lab point 4). Runs the consensus verifier, through contrib/pq-soundness/harness (pq-verdict),
# on the kit's negative corpus, the saved frames and any fuzz corpora, and compares the
# verdicts byte for byte across:
#
#   release        the verifier's own release profile (unwinding, overflow checks)
#   debugchecks    the same with debug assertions on
#   one-thread     release pinned to one CPU (taskset), RAYON_NUM_THREADS=1
#   shuffled       release, cases verified in another order (no state carried between calls)
#   small-stack    release, verifier on a thread with twice the smallest stack that works
#   memory-cap     release under an address-space limit of 1.5 times the smallest that works
#
# and finds the smallest stack and address space with which every case still gets a verdict.
# Below those limits the process must die (stack overflow or allocation failure abort the
# process; neither is caught as a rejection), never print a different verdict: that is checked
# at every probe. Panics caught as Reject::Internal are listed (each is a panic path).
#
#   contrib/pq-soundness/determinism.sh [extra corpus dir ...]
export LC_ALL=C
set -u
# shellcheck disable=SC1091
. "$(dirname "$0")/lib.sh"

D="$OUT/determinism"
mkdir -p "$D"
H="$KIT_DIR/harness"
T="$KIT_TARGET/harness"
(cd "$H" && CARGO_TARGET_DIR="$T" cargo build --locked --release --bin pq-verdict) || exit 2
(cd "$H" && CARGO_TARGET_DIR="$T" cargo build --locked --profile debugchecks --bin pq-verdict) || exit 2
REL="$T/release/pq-verdict"
DBG="$T/debugchecks/pq-verdict"

# Corpora: (kind, directory)
sets=()
[ -d "$OUT/corpus" ] && sets+=("case $OUT/corpus")
mkdir -p "$D/saved"
for f in "$REPO"/tests/data/pq/*.a8 "$REPO"/tests/data/pq/*.a9; do
    b=$(basename "$f")
    case "$b" in
        mainnet*) net=VEYMAIN1 ;; testnet*) net=VEYTEST1 ;; *) net=SYNTH001 ;;
    esac
    case "$b" in *.a9) p='\x09' ;; *) p='\x08' ;; esac
    { printf "$p"; printf '%s' "$net"; cat "$f"; } > "$D/saved/$b"
done
sets+=("case $D/saved")
for t in frame_decode verify_arbitrary verify_mutated; do
    c="$KIT_DIR/fuzz/corpus/$t"
    [ -d "$c" ] && [ -n "$(ls -A "$c" 2>/dev/null)" ] && sets+=("$t $c")
done
for extra in "$@"; do sets+=("case $extra"); done

run() { # run <name> <command...>: verdicts of every set, concatenated
    local name="$1"; shift
    : > "$D/$name.txt"; : > "$D/$name.err"
    local s kind dir rc=0
    for s in "${sets[@]}"; do
        kind=${s%% *}; dir=${s#* }
        "$@" --kind "$kind" "$dir" >> "$D/$name.txt" 2>> "$D/$name.err" || rc=$?
    done
    return $rc
}

say "== corpora"; for s in "${sets[@]}"; do say "   $s ($(find "${s#* }" -type f | wc -l) files)"; done
run release "$REL" || { say "release run failed"; exit 1; }
total=$(wc -l < "$D/release.txt")
accepted=$(awk '$2==0' "$D/release.txt" | wc -l)
internal=$(awk '$2==6' "$D/release.txt" | wc -l)
say "release: $total cases, $accepted accepted, $internal internal (caught panics)"
grep -h '^PANIC' "$D/release.err" | sort -u > "$D/panic-paths.txt"

status=0
compare() {
    if cmp -s "$D/release.txt" "$D/$1.txt"; then
        say "   $1: identical ($total verdicts)"
        printf '%s identical\n' "$1" >> "$D/summary.txt"
    else
        say "   $1: DIFFERENT"; diff "$D/release.txt" "$D/$1.txt" | head -n 20
        printf '%s DIFFERENT\n' "$1" >> "$D/summary.txt"
        status=1
    fi
}
: > "$D/summary.txt"
run debugchecks "$DBG"; compare debugchecks
RAYON_NUM_THREADS=1 run one-thread taskset -c 0 "$REL"; compare one-thread
run shuffled "$REL" --shuffle 12345; compare shuffled

# Smallest stack (verifier thread) with which every case gets its verdict.
probe_ok() { cmp -s "$D/release.txt" "$D/probe.txt"; }
probe_dies_cleanly() { # a run that failed must not have printed a different verdict
    # output is printed only at the end, so a dying run prints nothing or everything
    [ ! -s "$D/probe.txt" ] || probe_ok
}
lo=4096; hi=8388608
while [ $((hi - lo)) -gt 4096 ]; do
    mid=$(( (lo + hi) / 2 ))
    if run probe "$REL" --stack "$mid" 2>/dev/null && probe_ok; then hi=$mid; else
        probe_dies_cleanly || { say "   stack $mid: a different verdict"; status=1; }
        lo=$mid
    fi
done
min_stack=$hi
say "smallest verifier stack that works: $min_stack bytes"
run small-stack "$REL" --stack $((2 * min_stack)); compare small-stack
run below-stack "$REL" --stack $((min_stack / 2)) 2>/dev/null
cp "$D/below-stack.txt" "$D/probe.txt"; probe_dies_cleanly || { say "   below the smallest stack: a different verdict"; status=1; }

# Smallest address space (KiB, ulimit -v) with which every case gets its verdict.
lo=16384; hi=8388608
while [ $((hi - lo)) -gt 4096 ]; do
    mid=$(( (lo + hi) / 2 ))
    if (ulimit -v "$mid"; run probe "$REL") 2>/dev/null && probe_ok; then hi=$mid; else
        probe_dies_cleanly || { say "   address space $mid KiB: a different verdict"; status=1; }
        lo=$mid
    fi
done
min_as=$hi
say "smallest address space that works: $min_as KiB"
(ulimit -v $((min_as * 3 / 2)); run memory-cap "$REL"); compare memory-cap
peak=$(python3 -c 'import resource, subprocess, sys; subprocess.run(sys.argv[1:], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL); print(resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss)' "$REL" --kind case "$D/saved")
{
    echo "cases $total"
    echo "accepted $accepted"
    echo "internal $internal"
    echo "panic_paths $(wc -l < "$D/panic-paths.txt")"
    echo "min_stack_bytes $min_stack"
    echo "min_address_space_kib $min_as"
    echo "peak_rss_kib_saved_frames ${peak:-unknown}"
} >> "$D/summary.txt"
cat "$D/summary.txt"
[ "$internal" -eq 0 ] || { say "caught panics (panic paths):"; cat "$D/panic-paths.txt"; }
# Accepted cases must be exactly the honest saved frames.
bad_acc=$(awk '$2==0 && $3!="h"' "$D/release.txt" | grep -v -e "/saved/" -e "/corpus/honest/" | wc -l)
[ "$bad_acc" -eq 0 ] || { say "accepted cases outside the saved honest frames:"; awk '$2==0 && $3!="h"' "$D/release.txt" | grep -v -e /saved/ -e /corpus/honest/; status=1; }
echo "DETAIL $total verdicts identical across release, debug assertions, one thread, shuffled order, small stack and memory cap; smallest stack ${min_stack} B, address space ${min_as} KiB; $internal caught panics"
[ "$status" -eq 0 ] && [ "$internal" -eq 0 ]
